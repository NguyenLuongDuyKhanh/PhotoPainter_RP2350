# Build Instructions

Configure with CMake from the `PhotoPainter_RP2350` directory. This project
targets the RP2350; use an RP2350 board such as `pico2_w`, not the RP2040 board
`pico`. CMake caches the board per build directory, so use a fresh build
directory if an existing one was configured for a different board. An RP2040
configuration does not provide the RP2350 P-state API.

`LOG_LEVEL` accepts `ERROR` (errors only), `INFO` (errors and informational
messages), or `DEBUG` (all three levels); it defaults to `DEBUG`. The firmware
version is defined in [`firmware.json`](./firmware.json) and compiled into the
firmware. The default gallery sleep interval is configured there at
`gallery.default_sleep_interval_s` (1 to 86400 seconds); a valid value stored
in `configuration.json` on the SD card overrides this fallback.
The default Dashboard cadence is configured at
`gallery.default_dashboard_images_per_display` (1 to 4294967295 pictures);
the Home page can store an override in `configuration.json`.
The default additional image rotation is configured at
`gallery.default_image_rotation_degrees` (0 or 180 degrees); an
`image_rotation_degrees` value in `configuration.json` overrides it. It is
applied to the Dashboard and Wi-Fi setup screens, and added to Gallery's
automatic landscape/portrait orientation so both supported BMP dimensions
continue to fill the display.

Use the following commands to configure, build a target, or list the targets
available in the configured build:

```sh
mkdir build
cmake -S . -B build -DPICO_BOARD=pico2_w -DLOG_LEVEL=INFO
cmake --build build --target epd -j4
cmake --build build --target ota_release_assets -j4
cmake --build build --target help
cmake --build build -t clean
```

`epd` builds the firmware and its standard outputs (including
`build/epd.uf2`). `ota_release_assets` depends on `epd` and also packages
`release/epd.uf2`, `release/ota-manifest.json`, and
`release/ota-partition-table.uf2`; build this target when preparing OTA
assets. A normal build without `--target` builds all default targets, including
`ota_release_assets`. The target help command lists other targets available
for the current configuration, including component libraries and any example
executables.

On the first CMake configure for a build directory, CMake fetches
nlohmann/json v3.11.3 and LVGL v8.1.0 into `build/_deps`; their source files do
not need to be kept in `lib/`. The firmware writes a sample object to
`sample.json` at the root of an available SD card during startup.

## External libraries

The project uses four external libraries. Two are fetched automatically at
CMake configure time; two are vendored copies committed directly into `lib/`.
No manual download steps are required for a normal build.

### Fetched at configure time (`build/_deps/`)

CMake's `FetchContent` module downloads these on the first `cmake -S . -B build`
run. Subsequent runs and builds use the cached copy in `build/_deps/` without
re-fetching.

| Library | Version fetched | CMakeLists location |
|---------|----------------|---------------------|
| [nlohmann/json](https://github.com/nlohmann/json) | v3.11.3 | root `CMakeLists.txt` |
| [LVGL](https://github.com/lvgl/lvgl) | v8.1.0 | root `CMakeLists.txt` |

**nlohmann/json** is added as a header-only `INTERFACE` library. The single
amalgamated header `single_include/nlohmann/json.hpp` is its only consumed
artifact. It is used in `lib/Configuration/configuration_manager.cpp` for reading and writing
`configuration.json` on the SD card. CMake sets `JSON_NOEXCEPTION` for that
translation unit so exception paths are compiled out, which avoids linking
exception-handling runtime on bare-metal.

**LVGL** v8 is compiled from all `.c` files under `lvgl_SOURCE_DIR/src/`. It
is built with `LV_CONF_SKIP` and `LV_FONT_MONTSERRAT_48=1`; display driver
configuration is supplied at compile time by `examples/inc/lv_conf.h`. LVGL
renders the clock screen on the 7.3-inch e-paper display.

Both libraries are shallow clones (`GIT_SHALLOW TRUE`), so git fetches only the
tagged commit rather than the full repository history.

If the network is unreachable at configure time, CMake aborts with a fatal
error. Delete `build/` and re-run `cmake -S . -B build …` once the network is
available.

### Vendored copies (`lib/`)

These libraries are committed directly into the repository under `lib/`. They
require no separate download or submodule initialization.

**`lib/FatFs_SPI`** — SD card driver and FAT filesystem layer.  
Upstream: [carlk3/no-OS-FatFS-SD-SPI-RPi-Pico](https://github.com/carlk3/no-OS-FatFS-SD-SPI-RPi-Pico).  
The copy contains FatFs R0.14a (`ff14a/source/`) combined with carlk3's
SPI-based SD card driver (`sd_driver/`). The `hw_config.c` file from upstream
is excluded from the build (`CMakeLists.txt` comments it out); the project
supplies its own hardware configuration in `lib/Config/hw_config.c`. The
`FatFs_SPI` CMake target is an `INTERFACE` library that links
`hardware_spi`, `hardware_dma`, and `pico_stdlib`.

**`lib/mpu6050`** — MPU-6050 six-axis IMU driver.  
Upstream: [HumansAreWeak/rpi-pico-mpu6050](https://github.com/HumansAreWeak/rpi-pico-mpu6050).  
The copy builds a static library `haw_mpu6050` from `src/MPU6050.c` and
`src/mpu6050_app.c`. It is added to the build with `EXCLUDE_FROM_ALL` so it
is compiled only when `epd` links against it, not as a top-level default
target. The upstream `CMakeLists.txt` calls `pico_sdk_init()` and
`project()` independently; the top-level build uses
`add_subdirectory(lib/mpu6050 EXCLUDE_FROM_ALL)` to incorporate it as a
sub-build without re-initializing the SDK.

---

## Firmware version and OTA release assets

The version in [`firmware.json`](./firmware.json) is compiled into the
firmware. The OTA assets are generated in the root `release/` directory by the
`ota_release_assets` target described above.

The generated files are:

- `release/epd.uf2`: firmware image
- `release/ota-manifest.json`: board, version, size, and SHA-256
- `release/ota-partition-table.uf2`: RP2350 A/B partition table for one-time
  device setup

These are build outputs rather than source files. The packaging target checks
the firmware UF2 against the configured application slots and uses the Pico
SDK's version-matched `picotool` to generate the partition-table UF2. A
separate `picotool` apt package is not required. The three release files are
allowed by `.gitignore` so they can be committed with a release; other
temporary files in `release/` remain ignored.

To publish a release, update `version` in `firmware.json`, build the release
assets, and commit the firmware changes and all three release files. For
example, for version `1.2.3`:

```sh
git add firmware.json \
  release/epd.uf2 \
  release/ota-manifest.json \
  release/ota-partition-table.uf2
git commit -m "Prepare release v1.2.3"
git push origin master
git tag -a v1.2.3 -m "Release v1.2.3"
git push origin v1.2.3
```

The GitHub Actions workflow does not compile firmware. It verifies the
prebuilt files at the tagged commit, checks the tag and manifest versions and
firmware hash and UF2 structure, then attaches the files to the release. The
three release assets, `firmware.json`, partition definition, and OTA
validation scripts must be present in the tagged commit. Commit source and
workflow changes before preparing the release; commit the generated assets
before pushing the tag. See the
[OTA guide](./ProgressNotes/OTA.md) for device setup, update behavior, and
release details.

## NTP time, AON timer, and low-power cycle

After a successful NTP sync, the firmware passes the UTC Unix timestamp to
`rtc_set_system_time_from_ntp()` in `lib/RTC/aon_rtc_time.c`. This starts the
RP2350 always-on (AON) timer if it is not running, or sets its current time if
it is already running. The AON timer keeps UTC; the clock screen converts it to
Vietnam time (UTC+7) and displays `HH:MM` with LVGL on the 7.3-inch e-paper
when the Dashboard is enabled and due after the configured number of
successfully displayed Gallery pictures. A Dashboard turn uses the configured
Gallery sleep interval. If NTP synchronization fails, the firmware continues
with photo display; the relative low-power delay can still run on the AON timer.
Gallery fast-path wakes skip Wi-Fi and NTP, so after an initial NTP failure the
Dashboard remains unavailable until a normal startup retries synchronization.

The SD-card logger uses UTC from the most recent successful NTP response instead
of reading the PCF85063. It stores that epoch in `cached.json` at the SD-card
root. On startup, the logger uses the cached epoch until a fresh NTP response
arrives, so logging remains timestamped if synchronization fails or is pending.

At the end of normal processing, `rtc_timer_set()` in the RTC module prepares
the next low-power cycle. `AWAKE_TIME_MS` defaults to 10,000 ms; values below
that also wait the remaining time needed to leave at least 10 seconds for a
debugger to attach. It then calls the RP2350-specific
`low_power_pstate_for_ms()` for the configured Gallery sleep interval. P-state
powers down the running system and uses the AON timer to wake it; wake-up starts
firmware again from initialization. The AON start flag is stored as persistent
data so a previously synchronized timer is not reset during this cycle. If the
P-state call returns instead of entering low power, the firmware logs the error
and asserts.

If no NTP time was obtained and the AON timer has not been started before,
`rtc_timer_set()` starts it at its default zero-based time. This is sufficient
for the configured relative low-power delay but is not a valid wall clock. The
NTP-synchronized case supplies the correct UTC wall-clock time.

The NTP client tries each configured server up to three times. Each request
times out after 10 seconds, with a 5-second wait before the next attempt. If
the first six servers time out on all attempts, the last server is first tried
about 4 minutes 30 seconds after the initial request. If it succeeds on its
third attempt, that can take about 5 minutes total; if all servers fail, an
error is logged after about 5 minutes 10 seconds. DNS failures that return
immediately can shorten these times.

## Wi-Fi setup and web app

For access-point setup, dashboard routes, saved Wi-Fi configuration,
browser-side image conversion, upload limits, and SD-card image management,
see [CONFIGURATION_WEB_APP_INSTRUCTIONS.md](./CONFIGURATION_WEB_APP_INSTRUCTIONS.md).

## E-paper image transfer with DMA

The 7.3-inch, 800 × 480 e-paper driver transfers its packed image buffer to the
display controller using the Pico SDK DMA API. The 7-color image uses 4 bits
per pixel, so each refresh sends 192,000 bytes over the e-paper's `spi1`
interface. DMA moves these bytes from RAM to the SPI transmit FIFO, paced by
the `SPI1_TX` DREQ, instead of writing each byte individually from the CPU.

The driver keeps chip select asserted for the complete data burst and waits for
both the DMA transfer and the SPI peripheral to finish before issuing the
display refresh command. The wait is intentional: the controller must receive
the full image before refreshing. The SD card uses the separate `spi0`
interface. `hardware_dma` is linked by the `ePaper` target in
`lib/e-Paper/CMakeLists.txt`.

## SD-card image format and troubleshooting

The firmware's BMP reader (`GUI_ReadBmp_RGB_7Color` in
`lib/GUI/GUI_BMPfile.c`) expects uncompressed 24-bit BMP data (`BI_RGB`) with
pixels using exactly the seven e-paper colors: black `(0,0,0)`, white
`(255,255,255)`, green `(0,255,0)`, blue `(0,0,255)`, red `(255,0,0)`, yellow
`(255,255,0)`, and orange `(255,128,0)`. Prepare final images at 800 × 480 or
480 × 800. The firmware does not decode the JPEGs on the card, and the 32-bit
BMPs are not compatible with this reader.

The reader validates the BMP headers, dimensions, row orientation, and pixel
data, and rejects colors outside those seven exact values. Standard bottom-up
and top-down BMP row ordering are both handled. Keep only final,
firmware-compatible BMPs in `pic/`, which is the directory scanned in
automatic mode.

Card inspection on 2026-12-20 found that the 20 BMPs in `pic/` were complete,
uncompressed 24-bit files at the supported panel dimensions. However,
`output2.bmp`, `output3.bmp`, `output5.bmp`, `output8.bmp`, and `output11.bmp`
through `output15.bmp` contained colors outside the seven-color palette.
`index.txt` contained `4`, and the fourth entry in `fileList.txt` was
`pic/output12.bmp`; that file contained 44 distinct colors, with 141,066 of
its 384,000 pixels outside the supported palette. These are sufficient to
explain corrupted output without requiring an SD transfer failure. The BMPs
were inspected from the mounted card without modifying them.

Two additional implementation checks are relevant when troubleshooting:

- BMPs must be uncompressed 24-bit images at 800 × 480 or 480 × 800 and use
  only the seven supported colors. Malformed, truncated, or incompatible BMPs
  are rejected instead of being displayed with undefined pixels.
- `fil2array()` reads filenames from `fileList.txt` without trimming CR/LF
  before using them as paths. Trim line endings before `f_open`.
- In `lib/Config/hw_config.c`, duplicate `.ss_gpio` initializers overwrite
  `SD_CS_PIN` with `GPIO_DRIVE_STRENGTH_2MA` (GPIO 0). Remove the duplicate and
  keep the chip-select pin set to the board's configured GPIO 5. This can
  cause SD communication failures independently of BMP conversion.