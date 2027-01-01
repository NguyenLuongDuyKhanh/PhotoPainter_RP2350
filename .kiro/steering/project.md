---
inclusion: always
---

# PhotoPainter RP2350

PhotoPainter is C firmware for a Waveshare 7.3-inch 7-color e-paper display on a Raspberry Pi Pico 2 W (RP2350). It cycles through 7-color BMP images from an SD card, with Wi-Fi provisioning, NTP clock display, and OTA firmware updates.

The full agent policy, routing table, and detailed rules are in [`AGENTS.md`](../../AGENTS.md) and [`.agents/rules/`](../../.agents/rules/). Read `AGENTS.md` first for every session.

## Quick reference

- **Build:** `cmake -S . -B build -DPICO_BOARD=pico2_w -DLOG_LEVEL=INFO && cmake --build build -j4`
- **Target:** `epd` → `build/epd.uf2`
- **Hardware:** RP2350, 520 KB SRAM, no PSRAM, `spi1` for e-paper, `spi0` for SD card
- **Logging:** `LOG_ERROR` / `LOG_INFO` / `LOG_DEBUG` from `lib/Logger/log.h`
- **Version:** defined in `firmware.json`, compiled as `FIRMWARE_VERSION`
- **Pin assignments:** all in `lib/Config/DEV_Config.h`
- **Image format:** uncompressed 24-bit BMP, 800×480 or 480×800, 7 exact palette colors only
- **Web sources:** `lib/pico_w/wifi/ap_scan/content/` (edit these; not the generated `.inc`)
- **Config file:** `0:/configuration.json` on the SD card — saved Wi-Fi credentials and NTP epoch cache; managed by `lib/Configuration/configuration_manager.cpp` via `config_init()` / `config_save_wifi()` / `config_forget_wifi()` / `config_save_ntp_epoch()`
- **mDNS:** device registers as `photopainter.local` on the local network after a successful Wi-Fi connection; requires `LWIP_MDNS_RESPONDER=1` in both `lwipopts.h` and `CMakeLists.txt` `target_compile_definitions`
- **OTA:** requires A/B partition table and NTP sync; never remove `confirm_flash_update_boot()`
- **Power:** disable watchdog before P-state; complete SD writes before `powerOff()`
