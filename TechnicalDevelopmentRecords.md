# Technical Development Records

PhotoPainter RP2350 — lessons learned during development.
Each entry records a technical difficulty: the observed symptom, the investigation, and the fix.
Operational mistakes (incorrect device setup, wrong file copied, etc.) are not recorded here.

---

## TDR-003 — Power consumption analysis and improvement opportunities

**Date:** 2025  
**Component:** `main.c`, `lib/RTC/aon_rtc_time.c`, `lib/pico_w/wifi/ap_scan/wifi_ap_scan.c`, `lib/mpu6050/src/mpu6050_app.c`, `lib/e-Paper/EPD_7in3f.c`, `lib/led/led.c`  
**Firmware version at time of analysis:** post gallery-wake feature

---

### Context

PhotoPainter is a battery-powered photo frame. Its operating pattern is extreme: the device is active for roughly 15–25 seconds per cycle (boot, optional Wi-Fi, display refresh) and then sleeps for tens of seconds to hours. Every milliamp drawn during sleep shortens battery life proportionally. This entry documents what each subsystem currently does about power, what the published specifications say each state costs, and where improvements are available.

---

### Subsystem inventory

#### 1. RP2350 — P-state sleep (`low_power_pstate_for_ms`)

`rtc_timer_set()` in `lib/RTC/aon_rtc_time.c` calls `low_power_pstate_for_ms()` from the Pico SDK after `watchdog_disable()`. P-state is the RP2350's deepest available software-controlled sleep mode.

**What P-state does (RP2350 datasheet §2.10):**  
In P-state, both Cortex-M33 cores are clock-gated and the main system clocks are stopped. The always-on (AON) domain — which includes the AON timer, the RTC, and the persistent SRAM region used by `__persistent_data` — stays powered. The QMI (flash XIP), SRAM banks outside the AON region, USB, and all peripheral clocks are off. The AON timer fires after the programmed interval and the chip restarts from the boot ROM.

**Published current figures (RP2350 datasheet Table 2-x / §2.10):**  
- Active (both cores, 150 MHz): ~70–80 mA at 3.3 V  
- Sleep (clocks stopped, SRAM retained): ~0.18 mA  
- P-state / dormant (AON only): ~9–10 µA at 3.3 V  

The AON timer is the only clock source that must remain alive during P-state. The 9–10 µA figure is for the RP2350 die alone; it does not include the CYW43439 or any board-level peripherals.

**Current firmware behaviour:**  
`low_power_pstate_for_ms()` is called correctly. `watchdog_disable()` is called before it, which is required — an armed watchdog would fire during P-state entry. The `__persistent_data` variables (`run_count`, `aon_timer_started`, `gallery_mode_pending`) survive P-state correctly because they are in the AON SRAM region.

---

#### 2. CYW43439 Wi-Fi chip

The CYW43439 is the Wi-Fi and Bluetooth combo chip on the Pico 2 W. It is connected to the RP2350 via SPI and has its own internal power management modes.

**Published current figures (CYW43439 / AIROC datasheet):**  
- Active transmit (Wi-Fi AP, ~20 dBm): ~280–330 mA  
- Active receive: ~60–80 mA  
- Associated idle (power-save mode): ~1–2 mA  
- Deep sleep (chip off): ~200 µA or less depending on board keep-alive circuitry  

**Current firmware behaviour:**  
`wifi_ap_scan_wait_for_client()` calls `cyw43_arch_init()` at startup, starts the AP, and calls `cyw43_arch_deinit()` before returning — whether a client connected or not. This means the CYW43439 is powered down via the SDK before the rest of the active phase (NTP, display, file scan) runs. That is the correct order.

No explicit Wi-Fi power-save mode (`cyw43_wifi_pm()`) is set during the STA connection phase used for NTP and OTA. The SDK default is `CYW43_DEFAULT_PM`, which is power-save mode 2 (DTIM-based), not performance mode. This is the right default for short-lived NTP/OTA connections but is worth verifying stays in effect if the NTP or OTA path is extended.

After `cyw43_arch_deinit()`, the CYW43439 transitions to its lowest available state. Residual current on the Pico 2 W board depends on the pull state of the SPI lines; the SDK sets these to safe levels on deinit.

The 20-second AP window (`CLIENT_WAIT_MS 20000`) runs `cyw43_arch_poll()` in a tight `sleep_ms(100)` loop. During this window the CYW43439 is in full AP transmit/receive mode, which is the highest-current state in the entire boot cycle. If no client connects, 20 seconds of AP operation is paid on every boot.

---

#### 3. MPU6050 accelerometer / gyroscope

The MPU6050 is connected to I2C1 (shared with the PCF85063 RTC) at address 0x68. It is not used for any runtime function in the current firmware — `mpu6050_run_startup_diagnostics()` reads one sample set and logs it.

**Published current figures (MPU-6050 datasheet Table 3 / §3.1):**  
- Normal operation (gyro + accel + DMP active): ~3.9 mA at 3.3 V  
- Gyro standby (accelerometer only): ~300–500 µA  
- Accelerometer low-power mode (1.25 Hz ODR): ~10 µA  
- Sleep mode (all sensors off, register values retained): ~5 µA  

**Current firmware behaviour:**  
`mpu6050_run_startup_diagnostics()` in `lib/mpu6050/src/mpu6050_app.c`:

1. Calls `mpu6050_begin()`, which wakes the chip from its power-on sleep state.
2. Configures gyro at 2000 DPS and accelerometer at ±16 g.
3. Reads one sample via `mpu6050_event()`.
4. Calls `mpu6050_set_sleep_enabled(&mpu6050, true)` to return the chip to sleep mode.

The final `mpu6050_set_sleep_enabled(true)` correctly returns the MPU6050 to ~5 µA sleep mode before the rest of the boot cycle continues. The chip stays in sleep mode through the display phase and through P-state, since P-state does not cut I2C power; the chip retains its register state and stays asleep until the next `mpu6050_begin()` call on the next wake cycle.

This is handled correctly. The MPU6050 contributes ~5 µA to the sleep budget once the diagnostics function has returned.

---

#### 4. Waveshare 7.3-inch 7-color e-paper display (EPD_7IN3F)

E-paper displays are bistable: the image persists without power. Only the update phase draws significant current.

**Published current figures (Waveshare 7.3inch e-Paper (F) / UC8179C datasheet):**  
- Refresh (VCOM active, source drivers on): ~20–45 mA depending on image content  
- Deep sleep (command 0x07, check byte 0xA5): ~0.01 µA (essentially zero)  
- Standby (power-off command 0x02 issued, before deep sleep): ~0.5–1 µA  

The UC8179C panel controller has two power-off states: soft power-off (command `0x02`, issued inside `EPD_7IN3F_TurnOnDisplay`) which shuts the internal DCDC converters but leaves the controller register state accessible, and deep sleep (command `0x07` with check byte `0xA5`), which shuts all internal regulators and clocks completely. After deep sleep, a hardware reset is required to wake the display.

**Current firmware behaviour:**  
`EPD_7IN3F_TurnOnDisplay()` issues POWER_ON (0x04), then DISPLAY_REFRESH (0x12), then POWER_OFF (0x02) — the display DCDC is shut down after the refresh, while the controller stays in standby. `EPD_7IN3F_Sleep()` then issues DEEP_SLEEP (0x07, 0xA5), which drops the display to its true zero-current state.

`EPD_7IN3F_Sleep()` is called in every display path: inside `EPD_7in3f_display_BMP()`, inside `display_ntp_clock()` (via `lvgl_clock.c`), and inside `display_wifi_ap_setup()`. The EPD is placed into deep sleep before `rtc_timer_set()` begins the power-off sequence.

`EPD_POWER_EN` (GPIO 16) controls the EPD 3.3 V rail. It is driven high in `DEV_GPIO_Init()` at startup and is never explicitly driven low before P-state. The EPD panel's deep-sleep mode reduces its own current to ~0.01 µA, so the rail voltage reaching the panel during P-state does not cause significant leakage through the display. However, the LDO or switch that EPD_POWER_EN gates will draw its own quiescent current (typically 50–100 µA depending on component) while the pin is high. This is discussed in the improvement section.

---

#### 5. Battery switch (`BAT_OFF`, GPIO 18)

`powerOff()` in `lib/led/led.c` drives `BAT_OFF` low, which cuts the battery-to-system path via a load switch. This is a hard power cut: the entire board loses power except the RP2350 AON domain which is powered by the RTC coin cell or by a small capacitor, depending on board version.

`powerOff()` is called only in paths that will not return — after `rtc_timer_set()` asserts (which never returns) or after early-exit conditions. P-state sleep does not use `powerOff()`; the RP2350 stays powered via the battery through the AON domain.

The two paths are distinct:
- **P-state (`rtc_timer_set`):** RP2350 AON domain stays powered (~9 µA), CYW43439 is deinitialized, MPU6050 is in sleep, EPD is in deep sleep. Total system draw ≈ 10–20 µA.
- **Hard power-off (`powerOff()`):** Board loses all power except the AON domain supply. Not currently used in the gallery cycling path.

---

### Current sleep budget (estimated)

These figures apply during P-state between gallery cycles, based on published datasheet values.

| Component | State | Estimated current |
|-----------|-------|-------------------|
| RP2350 (AON only) | P-state | ~10 µA |
| CYW43439 | Deinitialized / off | ~200 µA |
| MPU6050 | Sleep mode (register retained) | ~5 µA |
| EPD panel | Deep sleep | <1 µA |
| EPD 3.3 V rail (EPD_POWER_EN high) | LDO/switch quiescent | ~50–100 µA |
| PCF85063 RTC | Running with alarm | ~250 nA |
| SD card | Idle / unselected | ~100–200 µA |
| LEDs (both off) | Off | 0 µA |
| **Estimated total** | | **~370–520 µA** |

The CYW43439 dominates the sleep budget. Its post-`cyw43_arch_deinit` current depends on how the Pico 2 W board holds the SPI and enable lines; the figure above assumes the chip is not fully powered down (it has no hard power switch on the Pico 2 W). If the CYW43439 reaches its deep-sleep state via the deinit sequence the figure drops toward 200 µA; if it does not, it stays near 1–2 mA.

---

### Improvement opportunities

#### A. Reduce the Wi-Fi AP window on gallery wake cycles (already implemented)

The gallery wake fast-path introduced alongside this TDR skips `wifi_ap_scan_wait_for_client()` entirely. The 20-second AP window and its full CYW43439 transmit current are only paid on genuine first boots or hard resets. This is the highest-value change already in place.

**Estimated saving:** ~280–330 mA × 20 s = avoided on every gallery wake cycle.

---

#### B. Drive `EPD_POWER_EN` low before P-state

`EPD_POWER_EN` (GPIO 16) is driven high at startup and never brought low. The LDO or load switch it controls keeps the EPD 3.3 V rail live during P-state. The EPD itself draws <1 µA in deep sleep, but the regulator has its own quiescent current (typically 50–100 µA).

**Proposed change:** Drive `EPD_POWER_EN` low after `EPD_7IN3F_Sleep()` returns and before `rtc_timer_set()`. On the next wake, `DEV_Module_Init()` restores it to high via `DEV_GPIO_Init()`.

```c
// In main.c, after run_display() returns (EPD is already in deep sleep):
DEV_Digital_Write(EPD_POWER_EN, 0);  // cut EPD 3.3 V rail
watchdog_disable();
rtc_set_gallery_mode();
rtc_timer_set(sleep_s * 1000u);
```

**Caution:** Confirm the board schematic shows no other device on the EPD_POWER_EN rail before adding this. Also confirm the LDO/switch output does not back-feed through any other path when driven low.

**Estimated saving:** 50–100 µA during P-state.

---

#### C. Gate the SD card CS pin during P-state

The SD card SPI CS pin (GPIO 5) is left deasserted (high) during P-state. Most SD cards enter a low-power idle state when CS is deasserted and the SPI clock is idle, drawing ~100–200 µA. Some cards have a sleep command (CMD5 in SDIO mode; not available in SPI mode) but there is no standard SPI-mode deep sleep for SD cards.

The practical improvement here is to verify the SD card in use has a low-idle current specification rather than switching to a different protocol. No firmware change is needed unless the SD card is found to draw significant current with CS deasserted.

---

#### D. Skip MPU6050 diagnostics on gallery wake

`mpu6050_run_startup_diagnostics()` is called on every boot including gallery wake cycles. It wakes the MPU6050, reads one sample (~3.9 mA for the duration of the I2C reads and the conversion), then puts it back to sleep. The active time is on the order of a few milliseconds, so the energy cost per cycle is small (~µJ), but the call is a diagnostic tool with no functional output — the result is only logged. It could be skipped on gallery wake cycles.

**Proposed change:** Move `mpu6050_run_startup_diagnostics()` to the full-boot path only, not inside the gallery wake fast-path. This is a trivial code change with a negligible energy benefit but removes the I2C traffic and the brief active phase from a path that is meant to be as short as possible.

---

#### E. Shorten `AWAKE_TIME_MS`

The firmware holds the RP2350 active for 10 seconds after completing its work (`sleep_ms(AWAKE_TIME_MS)` inside `rtc_timer_set()`). This window exists to allow a debugger to attach before P-state is entered. At 10 seconds × ~5 mA (RP2350 active, no Wi-Fi, no display) the fixed overhead per cycle is ~50 mJ regardless of the sleep interval.

For production use with short sleep intervals (e.g. 60 seconds), this 10-second hold represents 17% of the total cycle time spent fully awake doing nothing. Reducing `AWAKE_TIME_MS` or making it a build-time flag (`-DAWAKE_TIME_MS=0` for production, `10000` for debug) removes this overhead.

The code in `aon_rtc_time.c` already handles `AWAKE_TIME_MS < 10000` by padding to 10 seconds. Setting `AWAKE_TIME_MS=0` would use the full 10-second wait in that path. A cleaner approach is a separate `PRODUCTION_BUILD` flag that skips the wait entirely.

---

### General lesson: distinguish active phase from sleep phase clearly

The dominant power cost in a device like this is not the sleep state — it is the duration and current of the active phase. The two largest active-phase costs are the CYW43439 AP window (mitigated by the gallery wake fast-path) and the e-paper refresh (~20–45 mA for up to 15 seconds). Everything else is negligible by comparison. Optimising the sleep state from 500 µA to 200 µA saves less energy per day than eliminating one unnecessary Wi-Fi AP boot cycle.

---

## TDR-002 — SD card scan, image ordering, and RAM/compute trade-offs in file list management

**Date:** 2025  
**Component:** `examples/run_File.c`, `lib/json_sample.cpp`  
**Firmware version at time of discovery:** 0.0.x (design analysis, pre-implementation)

---

### Context

The firmware must present images in a deterministic order across P-state power cycles, with no PSRAM and a constrained 520 KB SRAM budget. Three files on the SD card implement this: `fileList.txt` (the ordered list of image paths), `index.txt` (the playback position), and `fileListNew.txt` plus `ls*` temp files (merge-sort scratch). Understanding the lifetime and cost of each file is necessary before changing the design.

---

### How the scan and ordering pipeline works

#### `fileList.txt` — three operating modes

`fileList.txt` is a scratch file at the SD root, generated and consumed entirely by the firmware. The user never needs to author it except in Mode 2.

| Mode | Behavior |
|------|----------|
| **Mode 0** | `sdScanDir()` walks `/pic` and writes every filename as `pic/<name>\r\n`. `file_sort()` then sorts it in place, using `fileListNew.txt` as the merge output and `ls0`…`ls999` as on-disk spill chunks. |
| **Mode 1** | Same scan as Mode 0, but `file_sort()` is not called. The file is left in raw directory-scan order. |
| **Mode 2** | The user supplies `fileList.txt` by hand before inserting the SD card. The firmware reads it as-is via `file_cat()` without scanning or sorting. |

In Modes 0 and 1 the file is regenerated from scratch on every boot. It has no persistent value between cycles.

#### Playback position — `index.txt`

`index.txt` is a one-line file at the SD root containing a single integer: the 1-based index of the next image to display. `getPathIndex()` reads it, `setPathIndex()` writes it. `updatePathIndex()` increments it inside `EPD_7in3f_display_BMP()`, after a successful display refresh, before `EPD_7IN3F_Sleep()`. This call ordering is important: the SD card is still powered and the write completes well before `rtc_timer_set()` begins the power-off sequence.

#### Sort algorithm — RAM vs. disk trade-off

`file_sort()` allocates a RAM buffer sized `fileNumber × fileLen` bytes (up to `100 × 100 = 10 000 bytes`). If the file list fits within that budget, the sort completes entirely in RAM and writes one output file (`fileListNew.txt`). When there are more than 100 filenames, intermediate chunks spill to `ls0`, `ls1`, … on the SD card and are merged in a second pass. The external-sort design exists because `fileList.txt` is addressed by line number: `fil2array(index)` reads only the one line at `index` cheaply via seek, so the file never has to be loaded into RAM in full.

This line-seek access pattern is what makes the text-file format efficient at display time. The sort cost — up to one full rewrite of the file list — is paid once per boot, not once per image.

---

### Why `index.txt` belongs in `configuration.json`

`index.txt` is a single integer whose only job is to survive the P-state power cycle. This is functionally identical to `ntp_epoch` and `sleep_interval_s` already stored in `configuration.json`. Migrating it follows the existing `config_get_*` / `config_save_*` API pattern with a default value of 1.

Benefits:
- One fewer file at the SD root for the user to encounter.
- Playback position is now part of the canonical configuration that can be backed up alongside Wi-Fi credentials.
- The write timing is safe: `updatePathIndex()` fires before `rtc_timer_set()`, so the JSON rewrite completes before the power-off path begins.

---

### Why `fileList.txt` must not be moved into `configuration.json`

| Factor | Detail |
|--------|--------|
| **Per-boot rewrite** | In Modes 0 and 1 the entire file list is regenerated each boot. Writing it into `configuration.json` means every boot rewrites Wi-Fi credentials, NTP epoch, sleep interval, and up to 100 filenames atomically. A write failure during that rewrite risks corrupting the credentials and epoch cache. |
| **Sort algorithm coupling** | `file_sort()` operates on `fileList.txt` in streaming 50-line chunks and spills intermediate results to `ls*` files. These operations are incompatible with the atomic-rewrite pattern used by `configuration.json`. Adapting the sort to work on a JSON array would require loading all filenames into RAM at once, collapsing the external-sort design and requiring ~10 KB of additional heap. |
| **Mode 2 usability** | In Mode 2 the user authors `fileList.txt` by hand. Forcing that to be JSON is strictly worse. |
| **No persistent value in Modes 0/1** | The file is a cache of the `/pic` directory scan. Nothing in it needs to survive between boots. |

---

### Decision

Migrate **`index.txt` only** into `configuration.json` as a new `"pic_index"` field. Leave `fileList.txt` and its sort temporaries as SD filesystem work files.

#### Changes required

| File | Change |
|------|--------|
| `lib/json_sample.h` | Add `config_get_pic_index()` and `config_save_pic_index(int)` declarations. |
| `lib/json_sample.cpp` | Implement both functions; add `pic_index` field to schema with default 1. |
| `examples/run_File.c` | Replace `setPathIndex()` / `getPathIndex()` bodies with config API calls; remove `isFileExist("index.txt")` check from `setFilePath()`; delete `index.txt` open/close/unmount pairs. |

#### Verification on device

1. Flash the new firmware.
2. On first boot, confirm `index.txt` does **not** appear on the SD card after the cycle completes.
3. Confirm `configuration.json` contains `"pic_index": 2` (or the next value) after the first image is displayed.
4. Power-cycle the device several times and confirm it advances through images in order, wrapping back to 1 after the last image.
5. Delete `configuration.json` from the SD card, reboot, and confirm the device starts from image 1 and recreates the file with `"pic_index": 2`.

---

### General lesson: match file lifetime to its semantic role

Files that are regenerated on every boot are caches, not configuration. Files that survive power cycles to preserve a single value are configuration. Mixing these into the same storage unit couples their failure modes unnecessarily. The right design keeps volatile caches as standalone work files on the filesystem and consolidates durable single-value state into the existing `configuration.json`.

---

## TDR-001 — OTA update failure: GitHub HTTPS redirect headers and XIP read-back

**Date:** 2025  
**Component:** `lib/pico_w/wifi/ota_release/ota_update.c`  
**Firmware version at time of discovery:** 0.0.3

---

### Issue 1 — GitHub redirect response headers overflow the parser buffer

#### Phenomenon

OTA fails at the very first HTTPS request, before any redirect is followed.

```
[ERROR] [ota_update.c:480 log_https_request_url] HTTPS request URL: https://github.com/.../releases/latest/download/ota-manifest.json
[ERROR] [ota_update.c:500 https_get] HTTPS request failed at redirect 0 (HTTP response headers exceed limit, URL length 101)
[ERROR] [ota_update.c:1018 ota_update_run] GitHub OTA manifest validation failed
```

#### Investigation

The OTA manifest and firmware UF2 are hosted on GitHub Releases. GitHub uses a two-hop redirect chain for `releases/latest/download` URLs:

| Hop | URL | Response |
|-----|-----|----------|
| 0 | `releases/latest/download/ota-manifest.json` | 302 → `releases/download/vX.Y.Z/ota-manifest.json` |
| 1 | `releases/download/vX.Y.Z/ota-manifest.json` | 302 → signed CDN URL on `release-assets.githubusercontent.com` |
| 2 | Signed CDN URL | 200 + body |

The HTTP client accumulated the full response header block into a fixed 2048-byte buffer (`char headers[OTA_HTTP_HEADER_CAPACITY]`) before parsing it. GitHub's 302 response at hop 0 includes a `Content-Security-Policy` header that is over 4300 bytes by itself. The total response header block measured at ~5600 bytes, far exceeding the 2048-byte buffer. The parser returned `"HTTP response headers exceed limit"` before reading the `Location:` field.

#### Fix

Replaced the monolithic buffer-then-parse approach with a streaming line-by-line parser.

- Removed `char headers[2048]` from `https_request_t`.
- Added `char header_line[OTA_HTTP_HEADER_LINE_CAPACITY]` (one-line scratch buffer), `size_t line_length`, and `bool status_parsed`.
- Split `parse_http_headers()` into three focused functions: `parse_http_status_line()`, `parse_http_header_field()`, and `validate_http_headers()`.
- Rewrote `consume_http_bytes()` to feed bytes into the scratch buffer one at a time. On each `\n`, parse the completed line and reset `line_length = 0`. Lines longer than `OTA_HTTP_HEADER_LINE_CAPACITY` set a `SIZE_MAX` sentinel and are silently discarded — they contain fields the OTA client never uses (CSP, cookies, etc.).

The parser now uses a fixed ~2 KB scratch buffer regardless of total response header size, and is robust to any future growth in GitHub's headers.

**Files changed:** `ota_update.c` — `https_request_t` struct, `OTA_HTTP_HEADER_CAPACITY` define replaced, `parse_http_headers` and `consume_http_bytes` rewritten.

---

### Issue 2 — Signed CDN redirect Location header silently discarded

#### Phenomenon

After Issue 1 was fixed, OTA proceeds through the first redirect but fails at the second.

```
[ERROR] [ota_update.c:542 log_https_request_url] HTTPS request URL: https://github.com/.../releases/download/v0.0.5/ota-manifest.json
[ERROR] [ota_update.c:562 https_get] HTTPS request failed at redirect 1 (unexpected HTTP response status, URL length 101)
[ERROR] [ota_update.c:572 https_get] HTTPS server returned status 302
[ERROR] [ota_update.c:1080 ota_update_run] GitHub OTA manifest validation failed
```

#### Investigation

The second 302 response (hop 1) carries a `Location:` header pointing to the signed CDN URL. Measured length of that URL: ~919 bytes. The full `Location:` header line is therefore ~929 bytes (`"Location: "` prefix + 919-byte URL).

The streaming parser introduced in Issue 1 set `OTA_HTTP_HEADER_LINE_CAPACITY` to 512 bytes. A 929-byte line exceeds this, so the sentinel path discarded it. After all headers were processed, `request->location` was empty. `validate_http_headers()` received a 302 with no location and returned `"unexpected HTTP response status"`.

The signed CDN URL is long because it embeds a SAS token, a JWT, and several signed query parameters that GitHub generates per-request.

#### Fix

Raised `OTA_HTTP_HEADER_LINE_CAPACITY` from 512 to `OTA_URL_CAPACITY + 16` (2064 bytes):

- `OTA_URL_CAPACITY` is 2048, which covers any redirect URL the OTA client accepts.
- Adding 16 bytes covers the longest field name + colon-space prefix (`"Location: "` is 10 characters).
- The CSP header (~4300 bytes) still exceeds this limit and continues to be discarded correctly.
- The struct is declared `static` inside `https_get`, so it lives in BSS and has no stack impact.

**Files changed:** `ota_update.c` — `OTA_HTTP_HEADER_LINE_CAPACITY` define updated with explanatory comment.

---

### Issue 3 — Flash read-back verification reads the wrong slot via XIP

#### Phenomenon

After Issues 1 and 2 were fixed, OTA downloads the firmware, writes it to the inactive partition, but fails during read-back verification.

```
[INFO ] [ota_update.c:1104 ota_update_run] Downloading firmware 0.0.5 (2279424 bytes)
[INFO ] [ota_update.c:1182 ota_update_run] Installing UF2 in inactive flash slot at 0x10002000 (1785856 bytes)
[ERROR] [ota_update.c:1002 flash_uf2] OTA flash read-back verification failed at block 0
[ERROR] [main.c:168 main] OTA update failed; continuing normal startup
```

The SHA-256 of the written data passed (no `"UF2 changed while programming"` error), confirming the write itself succeeded.

#### Investigation

The RP2350 partition table defines two 1744 KB application slots:

| Slot | Flash sectors | Flash offset | XIP storage address |
|------|--------------|--------------|----------------------|
| A    | 2 – 437      | `0x002000` – `0x1b6000` | `0x10002000` |
| B    | 438 – 873    | `0x1b6000` – `0x36a000` | `0x101b6000` |

`rom_get_uf2_target_partition` returned Slot A (`0x10002000`) as the inactive partition, meaning the device was running from Slot B.

The write used `rom_flash_op` with `CFLASH_ASPACE_VALUE_STORAGE`. With this flag the address is a raw flash storage address — ATRANS is **not** applied. Block 0 was correctly written to flash offset `0x2000` (Slot A start).

The read-back loop used:

```c
memcmp((const void *)(uintptr_t)(target_address + index * UF2_PAYLOAD_SIZE),
       block.data, UF2_PAYLOAD_SIZE)
```

This dereferences an XIP virtual address. The RP2350 QMI peripheral has ATRANS registers that implement a rolling-window address translation over XIP space. When the boot ROM loads Slot B, it programs ATRANS so that XIP address `0x10000000` maps to flash offset `0x1b6000` (Slot B start). Reading XIP address `0x10002000` therefore returns data from flash offset `0x1b6000 + 0x2000 = 0x1b8000` — 8 KB into Slot B — not Slot A's `0x2000` where the image was just written. The mismatch at block 0 was guaranteed.

#### Fix

Replaced the XIP `memcmp` with a `rom_flash_op` read using `CFLASH_ASPACE_VALUE_STORAGE`:

```c
uint8_t readback_buf[UF2_PAYLOAD_SIZE] __attribute__((aligned(4)));
for (uint32_t index = 0; index < block_count; ++index) {
    uint32_t flash_addr = target_address + index * UF2_PAYLOAD_SIZE;
    cflash_flags_t rb_flags = {
        .flags = (CFLASH_OP_VALUE_READ << CFLASH_OP_LSB) |
                 (CFLASH_SECLEVEL_VALUE_SECURE << CFLASH_SECLEVEL_LSB) |
                 (CFLASH_ASPACE_VALUE_STORAGE << CFLASH_ASPACE_LSB),
    };
    int rb_result = rom_flash_op(rb_flags, flash_addr, UF2_PAYLOAD_SIZE, readback_buf);
    // ... compare readback_buf against block.data from SD card
}
```

`CFLASH_ASPACE_VALUE_STORAGE` bypasses ATRANS, addressing flash directly at the same storage offset used during the write. The result is independent of which slot the device is currently running from.

The 256-byte `readback_buf` sits on the stack of `flash_uf2`. The pre-existing `rom_flash_flush_cache()` call before the loop was removed because STORAGE-space reads do not go through the XIP cache.

**Files changed:** `ota_update.c` — read-back loop in `flash_uf2` replaced.

---

### General lesson: XIP address ≠ flash storage address on RP2350 with A/B partitions

On RP2350 with an A/B partition table, the XIP window is remapped by the boot ROM to start at the active partition's flash offset. XIP virtual addresses are therefore partition-relative, not absolute flash addresses. Any code that writes to the inactive partition via `rom_flash_op STORAGE` and then reads back via XIP pointer dereference will read from the wrong location when the active and inactive slots differ.

**Rule:** Use `rom_flash_op` with `CFLASH_ASPACE_VALUE_STORAGE` for both write and read when operating on a partition that may not be the currently active one. Never use XIP pointer dereference (`*(uint32_t*)address`) to verify data written to the inactive partition.
