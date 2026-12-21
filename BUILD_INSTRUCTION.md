# Build Instructions

Configure the project with CMake and select the logging verbosity using
`LOG_LEVEL`. The level includes all more severe levels:

- `ERROR`: errors only
- `INFO`: errors and informational messages
- `DEBUG`: errors, informational messages, and debug messages

For example:

```sh
cmake -S . -B build -DPICO_BOARD=pico2_w -DLOG_LEVEL=INFO 
cmake --build build -j4
```

Replace `INFO` with `ERROR` or `DEBUG` as needed. If `LOG_LEVEL` is omitted,
it defaults to `DEBUG`.

This project targets the RP2350. Set `PICO_BOARD` to an RP2350 board (the
existing project build uses `pico2_w`). If a build directory was previously
configured for the RP2040 board `pico`, CMake may reuse that cached target.
That configuration does not provide the RP2350 P-state API, so compiling
`low_power_pstate_for_ms` can fail with an implicit-declaration error. Change
the board setting and reconfigure; if the cached build still targets RP2040,
use the fresh-build steps below.

## Fresh build

To remove the CMake cache, fetched dependencies, and all other generated build
files, run these commands from the `PhotoPainter_RP2350` directory:

```sh
rm -rf build
cmake -S . -B build -DLOG_LEVEL=INFO -DPICO_BOARD=pico2_w
cmake --build build
```

The configure step will download nlohmann/json and LVGL again. If you use a
different build directory, remove that directory instead of `build`.

On the first CMake configure for a build directory, CMake fetches
nlohmann/json v3.11.3 and LVGL v8.1.0 into `build/_deps`; their source files do
not need to be kept in `lib/`. The firmware writes a sample object to
`sample.json` at the root of an available SD card during startup.

## NTP time, AON timer, and low-power cycle

After a successful NTP sync, the firmware passes the UTC Unix timestamp to
`rtc_set_system_time_from_ntp()` in `lib/RTC/aon_rtc_time.c`. This starts the
RP2350 always-on (AON) timer if it is not running, or sets its current time if
it is already running. The AON timer keeps UTC; the clock screen converts it to
Vietnam time (UTC+7) and displays `HH:MM` with LVGL on the 7.3-inch e-paper for
one minute. The firmware then continues the normal SD-card/photo display flow.
If NTP synchronization fails, it skips the clock and continues startup; the
AON timer is still started later if needed so the relative low-power delay can
run.

The SD-card logger uses UTC from the most recent successful NTP response instead
of reading the PCF85063. It stores that epoch in `cached.json` at the SD-card
root. On startup, the logger uses the cached epoch until a fresh NTP response
arrives, so logging remains timestamped if synchronization fails or is pending.

At the end of normal processing, `rtc_timer_set()` in the RTC module prepares
the next low-power cycle. `AWAKE_TIME_MS` defaults to 10,000 ms; values below
that also wait the remaining time needed to leave at least 10 seconds for a
debugger to attach. It then calls the RP2350-specific
`low_power_pstate_for_ms()` for 60 seconds. P-state powers down the running
system and uses the AON timer to wake it; wake-up starts firmware again from
initialization. The AON start flag is stored as persistent data so a previously
synchronized timer is not reset during this cycle. If the P-state call returns
instead of entering low power, the firmware logs the error and asserts.

If no NTP time was obtained and the AON timer has not been started before,
`rtc_timer_set()` starts it at its default zero-based time. This is sufficient
for the relative 60-second low-power delay but is not a valid wall clock. The
NTP-synchronized case supplies the correct UTC wall-clock time.

The NTP client tries each configured server up to three times. Each request
times out after 10 seconds, with a 5-second wait before the next attempt. If
the first six servers time out on all attempts, the last server is first tried
about 4 minutes 30 seconds after the initial request. If it succeeds on its
third attempt, that can take about 5 minutes total; if all servers fail, an
error is logged after about 5 minutes 10 seconds. DNS failures that return
immediately can shorten these times.

## Temporary Wi-Fi scan access point

On startup, the e-paper setup screen shows QR codes for joining the `picow_test`
access point (password `password`) and opening its setup page, along with
manual connection details. After drawing the screen, the Pico W waits up to 20
seconds for a device to connect. The serial log also prints the connection
details. Once connected, open `http://192.168.4.1/` in a browser to see the
device dashboard, including the access-point SSID and IP address. Use `/wifi`
to view nearby networks; scans and the page update every 10 seconds. Use
`/images` to browse files in `/pic`, preview BMPs, remove files, and upload BMP
images. Saved networks have a
**Connect** button. Selecting one attempts to connect with its stored
password while keeping the setup page available; after a successful
connection, the access point and web server shut down and normal startup
continues using those credentials for NTP. A failed attempt leaves the setup
page running so another network can be selected. Captive-portal checks and
other unknown URLs redirect to the home page. If no device connects within 20
seconds, the access point shuts down and normal PhotoPainter startup continues.
Scan records are grouped by BSSID, keeping the strongest RSSI measurement for
each access point; different BSSIDs sharing an SSID remain separate entries.
Networks with a non-empty saved password are marked **Saved** in the list.
Before serving the page, the firmware creates `save_wifi.json` at the SD-card
root with an empty `saved_wifi` array if it is missing. Existing files are
validated for that array and string `ssid`/`password` fields; invalid files are
left unchanged and reported in the serial log. Validation is limited to 64 KiB.

The image uploader accepts BMP files up to 5 MiB. Files are streamed to `/pic`
on the SD card without buffering the complete upload in RAM. If a filename
already exists, a numeric suffix is added rather than overwriting the existing
image. Filenames may contain letters, numbers, periods, underscores, and
hyphens. The `/images` page lists up to 32 files at a time; BMP data is streamed
to the browser only when its Preview button is selected.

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

The reader compares each pixel against those seven exact RGB values. For any
other color it currently leaves the destination color undefined, which can
produce visibly corrupted pixels. Either convert images to the exact seven
colors before putting them in `pic/`, or update the firmware to map arbitrary
input colors to the nearest supported color and reject malformed or truncated
BMPs. Keep only the final, firmware-compatible BMPs in `pic/`, which is the
directory scanned in automatic mode.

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

- The reader does not account for BMP's bottom-up row order, so standard
  positive-height BMPs may display vertically inverted. It also must check
  actual byte counts returned by `f_read`, not only its status.
- `fil2array()` reads filenames from `fileList.txt` without trimming CR/LF
  before using them as paths. Trim line endings before `f_open`.
- In `lib/Config/hw_config.c`, duplicate `.ss_gpio` initializers overwrite
  `SD_CS_PIN` with `GPIO_DRIVE_STRENGTH_2MA` (GPIO 0). Remove the duplicate and
  keep the chip-select pin set to the board's configured GPIO 5. This can
  cause SD communication failures independently of BMP conversion.