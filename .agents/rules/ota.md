## OTA Firmware Updates

### Overview

OTA downloads a versioned UF2 from the project's GitHub repository, stages it on the SD card, verifies its SHA-256 and RP2350 UF2 structure, writes the inactive application partition, reads the written image back, and reboots into the RP2350 try-before-you-buy (TBYB) flow. HTTPS certificate validation is enforced (`ALTCP_MBEDTLS_AUTHMODE=MBEDTLS_SSL_VERIFY_REQUIRED`).

The firmware only installs a release with a higher `firmware.json` version than the currently running version. If no update is available, verification fails, or the network/SD card fails, the current firmware continues normal startup.

### Partition table

OTA requires the RP2350 A/B partition table (`ota-partition-table.uf2`). The table reserves two 1744 KiB ARM-S application slots. The build asserts the firmware fits within that slot size.

**One-time device setup** (required before the first OTA):
1. Hold BOOTSEL while connecting to USB.
2. Copy `ota-partition-table.uf2` from a GitHub release to the `RPI-RP2` drive.
3. Re-enter BOOTSEL mode.
4. Copy the matching `epd.uf2` to `RPI-RP2`.

Always install the matching firmware UF2 immediately after the partition table.

### TBYB confirmation

The firmware confirms the OTA image in `confirm_flash_update_boot()` in `main.c` by calling `rom_explicit_buy()`. This runs at every startup; it is a no-op when the last boot was not a flash-update boot. The RP2350 boot ROM rolls back an unconfirmed image on reset. Do not remove or delay this call.

### OTA trigger

The user selects **Connect & update** on the web dashboard instead of **Connect**. OTA requires a successful NTP sync (for HTTPS certificate date checks); `update_requested` is ignored if NTP fails. The OTA flow runs in `lib/pico_w/wifi/ota_release/ota_update.c`.

GitHub's `releases/latest/download` URLs redirect to signed asset URLs. The
HTTPS client allows up to 2048 bytes for those URLs and logs the current
request URL when an HTTPS request attempt fails. Logged URLs are capped at 160
characters and omit query strings to avoid exposing signed asset credentials.

After OTA completes or fails, the firmware continues the normal NTP clock and photo display flow. The updated image is confirmed after the e-paper driver initializes; this gives the boot ROM sufficient time to validate the image under the TBYB protocol.

### Firmware versioning

The version is defined once in `firmware.json` as a `version` field such as `"version": "X.Y.Z"`. CMake reads this at configure time and compiles `FIRMWARE_VERSION` as a string into the binary. The file also contains build configuration such as `wifi` and `ota`. Do not hardcode version strings anywhere else.

To release a new version:
1. Update `version` in `firmware.json`.
2. Commit the change.
3. Push a matching `vX.Y.Z` tag.

The GitHub Actions workflow builds for `pico2_w` and publishes `epd.uf2`, `ota-manifest.json` (board, version, size, SHA-256), and `ota-partition-table.uf2` to the release. The firmware uses `ota.repository` from `firmware.json`. CMake validates the
owner/repository format and compiles `releases/latest/download` URLs for the
manifest and firmware.

Do not publish a release tag without hardware-testing the full OTA flow: network download, SHA-256 verification, flash write, readback, TBYB reboot, confirmation, and rollback on a failed confirmation.

### mbedTLS configuration

The mbedTLS config is at `lib/pico_w/wifi/ota_release/mbedtls_config.h`. It is set via `PICO_MBEDTLS_CONFIG_FILE` before `pico_sdk_init()`. Do not add `mbedtls_config_examples_common.h` as a replacement; the OTA TLS client requires specific cipher suites and certificate verification mode.
