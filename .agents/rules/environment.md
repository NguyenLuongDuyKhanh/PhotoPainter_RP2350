## Build Environment

### Platform detection

Use the session's `uname -s`: `MINGW64_NT-*` is Windows Git Bash, `Linux` is Linux/WSL, and `Darwin` is macOS. Select host-compatible shell commands accordingly.

### CMake build system

This project uses CMake with the Pico SDK. The primary target is `pico2_w` (RP2350). Do not set a different `PICO_BOARD` without explicit human instruction; an RP2040 board (e.g. `pico`) does not provide the RP2350 P-state API and will cause compile errors in `lib/RTC/aon_rtc_time.c`.

Standard build commands:
```sh
cmake -S . -B build -DPICO_BOARD=pico2_w -DLOG_LEVEL=INFO
cmake --build build -j4
```

`LOG_LEVEL` accepts `ERROR`, `INFO`, or `DEBUG` (default `DEBUG`). Pass it as a CMake flag, not an environment variable.

### Fresh build

When the CMake cache is stale or the board setting changed, delete the entire build directory before reconfiguring:
```sh
rm -rf build
cmake -S . -B build -DLOG_LEVEL=INFO -DPICO_BOARD=pico2_w
cmake --build build
```

The configure step fetches `nlohmann/json v3.11.3` and `LVGL v8.1.0` into `build/_deps`. These are fetched automatically; do not add them to `lib/` or vendor them manually.

### Firmware version

The firmware version is defined in [`firmware.json`](../../firmware.json) as a `version` field. CMake reads this file at configure time and compiles `FIRMWARE_VERSION` as a string into the binary. To change the version, edit `firmware.json`; do not hardcode version strings in C source.

The version must match `^[0-9]+\.[0-9]+\.[0-9]+$`. CMake rejects other formats.

The default gallery sleep interval is set by
`gallery.default_sleep_interval_s` in `firmware.json`. CMake validates a value
from 1 to 86400 seconds and compiles it into the firmware as
`GALLERY_DEFAULT_SLEEP_INTERVAL_S`. A valid `sleep_interval_s` in the SD-card
`configuration.json` takes precedence.

### Build output target

The CMake executable target is `epd`. Build it specifically to avoid rebuilding unrelated targets:
```sh
cmake --build build --target epd -j4
```

The build produces `build/epd.uf2`, `build/epd.bin`, and related files. `build/` is a local artifact; do not stage it.

### Pico SDK location

The SDK is imported via `pico_sdk_import.cmake`. Its location is determined by the `PICO_SDK_PATH` environment variable or by the CMake toolchain file. Do not modify `pico_sdk_import.cmake`. The mbedTLS config is at `lib/pico_w/wifi/ota_release/mbedtls_config.h`; it is set before `pico_sdk_init()` in `CMakeLists.txt`.

### Generated files

Do not edit generated files. The Pico SDK HTTP content generator produces `build/lib/pico_w/wifi/ap_scan/generated/pico_fsdata.inc` from the web content sources in `lib/pico_w/wifi/ap_scan/content/`. Edit the source files and rebuild; the generated file is recreated automatically.

### lwIP and mDNS configuration

lwIP options for the `epd` target are split across two files:

- `lib/pico_w/wifi/access_point/lwipopts.h` — included by all translation units that include a lwIP header. Sets httpd options (`LWIP_HTTPD_CGI`, `LWIP_HTTPD_SSI`, etc.) and mDNS prerequisites (`LWIP_MDNS_RESPONDER`, `LWIP_IGMP`, `LWIP_NUM_NETIF_CLIENT_DATA`).
- `CMakeLists.txt` — `target_compile_definitions(epd PRIVATE LWIP_MDNS_RESPONDER=1 LWIP_IGMP=1 LWIP_NUM_NETIF_CLIENT_DATA=1)` propagates these defines to all sources compiled into `epd`, including the lwIP mDNS source files pulled in by `pico_lwip_mdns`.

If you add a new lwIP feature that requires a compile-time option, set it in both places: `lwipopts.h` for header visibility and `CMakeLists.txt` for source-file compilation. Setting it only in `lwipopts.h` will not reach lwIP's own `.c` files unless CMake is re-run after the header change. Setting it only in `CMakeLists.txt` avoids that problem but may leave headers without the guard if another translation unit includes them before `lwipopts.h` is processed.

The `pico_lwip_mdns` library is linked via `picow_ap_scan`'s `target_link_libraries(INTERFACE pico_lwip_mdns)` in `lib/pico_w/wifi/ap_scan/CMakeLists.txt`. After adding or removing a lwIP library there, re-run `cmake -S . -B build …` before rebuilding; CMake does not detect the change automatically in all environments.

### Local configuration

Do not stage personal build paths, credentials, or port settings. If a local CMake preset or override file is needed, use an ignored file such as `CMakeUserPresets.json` and document it in a comment, not in the shared `CMakeLists.txt`.
