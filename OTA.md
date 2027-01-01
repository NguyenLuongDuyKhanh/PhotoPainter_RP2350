# PhotoPainter OTA updates

The updater is an explicit action in the saved-network Wi-Fi page. It connects
to the selected network, waits for NTP time, downloads the latest release from
the repository configured by `ota.repository` in `firmware.json` over
certificate-verified HTTPS, and
stages the UF2 on the SD card. It checks the manifest version, file size,
SHA-256, RP2350 ARM-S UF2 block sequence, target addresses, and slot capacity
before writing the inactive flash partition. It hashes the staged UF2 again
while installing and compares every programmed payload block with flash
read-back before rebooting.

The SHA-256 value is integrity protection, not a separate firmware signature:
the manifest and image are trusted through the HTTPS certificate chain and
GitHub release publishing account.

The application uses RP2350 A/B partitions, each 1744 KiB. New firmware boots
as a try-before-you-buy image. The e-paper driver must initialize before
PhotoPainter explicitly confirms the new image; if it cannot, the boot ROM
rolls back on reboot. The OTA path is unavailable unless the device has the
partition layout described below and an SD card with enough staging space.

## One-time device setup

OTA requires the RP2350 A/B partition table. Existing devices need this
one-time USB setup before they can receive OTA updates. Use the two assets from
the same release:

1. Hold **BOOTSEL** while connecting the Pico 2 W to USB.
2. Copy `ota-partition-table.uf2` from a GitHub release to the `RPI-RP2` drive.
3. After the device restarts, enter BOOTSEL mode again.
4. Copy that release's `epd.uf2` to `RPI-RP2`.
5. Reboot and confirm PhotoPainter starts normally.

Installing the partition table changes the device's flash layout. Always
install the matching `epd.uf2` immediately afterward; do not leave the device
with only the new table. The firmware UF2 is loaded by the boot ROM into an
application slot.

## Installing an OTA update

Use the local Wi-Fi setup page to connect to a saved network. Choose **Connect
& update** to request an update; **Connect** keeps the existing behavior.
Updates start only after NTP succeeds so HTTPS certificate dates can be
checked. The firmware only installs a release newer than its current
`firmware.json` version. The SD card must be present and have enough free space
for the staged UF2.

If no update is available, the release is invalid, the network/SD card fails,
or verification fails, the current firmware continues normal startup. The
updated image is explicitly confirmed after the e-paper driver initializes;
the boot ROM otherwise rolls back a try-before-you-buy image.

## Publishing releases

Set `version` and `ota.repository` in `firmware.json`, commit the change, then
push a matching `v<version>` tag (for example `v1.2.3`). CMake parses the
repository at configure time and uses it to compile the latest-release manifest
and firmware URLs. A normal CMake build generates the
firmware, manifest, and bootstrap partition table in the root `release/`
directory. A full default build (`cmake --build build`) includes these assets.
To build only the firmware and release assets, without unrelated targets:

```sh
cmake --build build --target ota_release_assets
```

The three generated assets are allowed by `.gitignore` so they can be committed
with a release; temporary files in `release/` remain ignored. The
[release workflow](../.github/workflows/ota-release.yml) does not compile or
generate assets. It checks out the tagged commit, validates the prebuilt files,
and uploads them. Thus the tagged commit must include all three files,
`firmware.json`, the OTA partition definition, and the asset-generation and
validation scripts (`scripts/create_ota_release.py` and
`scripts/verify_ota_release.py`). Commit source and workflow changes before
preparing the release; commit the generated assets before pushing the tag.

- `epd.uf2`: application firmware
- `ota-manifest.json`: board, version, byte size, and SHA-256
- `ota-partition-table.uf2`: one-time bootstrap partition table

For a release tag:

```sh
cmake --build build --target ota_release_assets
git add firmware.json \
  release/epd.uf2 \
  release/ota-manifest.json \
  release/ota-partition-table.uf2
git commit -m "Prepare release v1.2.3"
git push origin master # push to branch but not trigger OTA
git tag -a v1.2.3 -m "Release v1.2.3"
git push origin v1.2.3 # push to tag to trigger OTA
```

The workflow checks that the tag, `firmware.json`, and manifest versions
match; verifies the firmware size, SHA-256, and UF2 blocks; then publishes the
three assets listed above. Push a tag only after its prebuilt assets are
committed.

To delete an old tag:

```sh
git tag -d v0.0.2
git push origin --delete v0.0.2
```

To delete an old release and its tag:

```sh
gh release delete v0.0.2 --yes --cleanup-tag
```

The manifest and UF2 must be attached to the same GitHub release. The device
uses `releases/latest/download` URLs compiled by CMake from
`ota.repository` in `firmware.json`.
GitHub redirects these URLs to signed asset URLs; the updater supports those
redirects and logs the failure stage without printing signed query parameters.

## Validation and limitations

The firmware-only build is:

```sh
cmake --build build --target epd
```

The release build checks every firmware UF2 block's markers, address, family
ID, sequence, and payload size, and generates the partition-table UF2 with
`picotool`. Before deploying, hardware testing is required for Wi-Fi/TLS,
SD-card staging, interrupted downloads, flash switching, TBYB rollback, and
the one-time bootstrap procedure. The update UI is available for saved Wi-Fi
networks; joining a new network does not start an update in that same session.

The current local build uses 1,141,840 bytes of text and 177,788 bytes of BSS.
The OTA-specific static HTTP, manifest, and boot-ROM work buffers account for
about 10.3 KiB of BSS; TLS also needs transient heap while downloading. Its
UF2 payload is 1,137,920 bytes, leaving about 648,000 bytes (633 KiB) within
each 1744 KiB application slot.
