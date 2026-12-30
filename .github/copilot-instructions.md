# PhotoPainter RP2350 — Copilot instructions

PhotoPainter is C firmware for a Waveshare 7.3-inch 7-color e-paper display on a Raspberry Pi Pico 2 W (RP2350). It cycles through 7-color BMP images from an SD card, with Wi-Fi provisioning, NTP clock display, and OTA firmware updates. The RP2350 has 520 KB on-chip SRAM and no PSRAM.

For full policy and detailed rules, read [`AGENTS.md`](../AGENTS.md) and the files under [`.agents/rules/`](../.agents/rules/).

## Key facts for Copilot completions

### Build system
- CMake with the Pico SDK. Target board: `pico2_w`. Build: `cmake -S . -B build -DPICO_BOARD=pico2_w -DLOG_LEVEL=INFO && cmake --build build -j4`.
- Firmware version is in `firmware.json`; do not hardcode version strings in C.
- `nlohmann/json v3.11.3` and `LVGL v8.1.0` are fetched automatically into `build/_deps`.
- The CMake executable target is `epd`. Output is `build/epd.uf2`.

### Hardware pins
All GPIO constants are in `lib/Config/DEV_Config.h`. Do not hardcode pin numbers:
- e-paper: `spi1`, CS=GPIO 9, CLK=GPIO 10, MOSI=GPIO 11, DC=GPIO 8, RST=GPIO 12, BUSY=GPIO 13
- SD card: `spi0`, CS=GPIO 5, CLK=GPIO 2, MOSI=GPIO 3, MISO=GPIO 4
- RTC (PCF85063): `i2c1`, SDA=GPIO 14, SCL=GPIO 15, INT=GPIO 6

### Logging
Use `LOG_ERROR`, `LOG_INFO`, `LOG_DEBUG` from `lib/Logger/log.h`. Not `printf` for application logging.

### 7-color BMP format
Images must be uncompressed 24-bit BMP (`BI_RGB`) at 800×480 or 480×800 using only these exact RGB values: black (0,0,0), white (255,255,255), green (0,255,0), blue (0,0,255), red (255,0,0), yellow (255,255,0), orange (255,128,0).

### Memory
No PSRAM. 520 KB on-chip SRAM total. The 4-bit-per-pixel frame buffer is 192,000 bytes. Avoid a second full display buffer. No dynamic heap allocation in the main display loop.

### Power
The low-power cycle uses RP2350 P-state via `low_power_pstate_for_ms()`. Disable the watchdog before entering P-state. Do not call `powerOff()` while SD writes are in progress.

### Web content
Web page sources are in `lib/pico_w/wifi/ap_scan/content/`. The Pico SDK embeds them into the firmware at build time. Edit sources; do not edit `build/.../generated/pico_fsdata.inc`.

### OTA
OTA requires the RP2350 A/B partition table (one-time setup) and a successful NTP sync. `confirm_flash_update_boot()` in `main.c` must run at every startup; do not remove or delay it.

### SD card known issues
- `hw_config.c` must set `SD_CS_PIN` (GPIO 5) as the chip-select, not a drive-strength constant.
- `fileList.txt` lines must not contain trailing `\r`; trim line endings before using them as file paths.
