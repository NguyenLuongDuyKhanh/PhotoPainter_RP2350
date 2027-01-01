# PhotoPainter RP2350

Firmware for a Waveshare 7.3-inch 7-color e-paper display driven by a Raspberry Pi Pico 2 W (RP2350). The device cycles through 7-color BMP images stored on an SD card, with Wi-Fi provisioning, NTP clock display, and OTA firmware update support.

---

## Boot sequence

The firmware has two boot paths. Which path runs depends on a flag stored in the RP2350's always-on (AON) SRAM, a region that survives P-state sleep but is cleared on a hard reset or power cycle.

### First boot (fresh power-on or hard reset)

The AON flag is not set, so the full setup flow runs:

1. **Hardware init** — peripherals, RTC, SD card, logger.
2. **Wi-Fi provisioning** — the device starts a Wi-Fi access point and waits up to 20 seconds for a browser client. The user can join a saved network, enter new credentials, upload images, or request an OTA update.
3. **NTP sync** — connects to the selected network and fetches the current time. Sets the AON timer to the UTC epoch so the wall clock persists through sleep cycles.
4. **OTA update** (if requested and NTP succeeded) — downloads and flashes the new firmware image.
5. **File list** — scans `/pic` on the SD card, sorts the filenames, and writes the list to `fileList.txt`.
6. **Display turn** — when Dashboard is enabled and due after the configured number of pictures, shows the valid AON clock for the configured Gallery sleep interval; otherwise displays the next BMP image.
7. **Photo progress** — after a picture refresh, advances the photo index and Dashboard cadence in `configuration.json`.
8. **Gallery mode flag set** — marks AON SRAM so the next boot takes the gallery fast-path.
9. **P-state sleep** — the AON timer is armed for the configured sleep interval (default 60 seconds), then the device enters P-state. The AON timer fires after the interval and the RP2350 restarts from `main()`.

### Gallery wake (AON timer wake)

The AON flag is set, so the setup flow is skipped entirely:

1. **Hardware init** — peripherals, RTC, SD card, logger (same as above).
2. **Flag check** — `rtc_is_gallery_wake()` detects the flag and clears it immediately, so a subsequent hard reset does not inherit gallery mode.
3. **File list reload** — re-reads `fileList.txt` to restore the in-memory file count (`scanFileNum`).
4. **Display turn** — shows the Dashboard when it is enabled, due, and the AON clock has valid NTP time; otherwise renders the next BMP image.
5. **Progress update** — only after a photo, advances its index and Dashboard cadence in `configuration.json`.
6. **Gallery mode flag set** — re-arms the flag for the next wake cycle.
7. **P-state sleep** — same as above.

This cycle repeats indefinitely. Wi-Fi and OTA are not involved in gallery
wake cycles. If the Dashboard is due but the AON clock has never been set by
NTP, the firmware continues displaying pictures.

### Interrupting gallery mode

A hard reset or power cycle clears the AON SRAM, which clears the gallery flag. The next boot runs the full setup flow, allowing Wi-Fi reconfiguration, image uploads, or a firmware update.

### Sequence diagram

```
Power on / hard reset
        │
        ▼
  Hardware init
  Wi-Fi provisioning
  NTP sync
  OTA (if requested)
  File list scan
  Dashboard due and enabled?
    yes + valid AON time ──► Dashboard
    no ────────────────────► Photo display ──► Progress advance
        │
        ▼
  Set gallery flag
  Enter P-state sleep
        │
  (AON timer fires)
        │
        ▼
  Hardware init
  Gallery flag? ──yes──► File list reload
                          Dashboard due and clock valid?
                            yes ──► Dashboard
                            no ───► Photo display ──► Progress advance
                          Set gallery flag
                          Enter P-state sleep
                                │
                          (repeats)
```
