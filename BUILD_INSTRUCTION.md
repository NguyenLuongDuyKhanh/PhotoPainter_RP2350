# Build Instructions

Configure the project with CMake and select the logging verbosity using
`LOG_LEVEL`. The level includes all more severe levels:

- `ERROR`: errors only
- `INFO`: errors and informational messages
- `DEBUG`: errors, informational messages, and debug messages

For example:

```sh
cmake -S . -B build -DLOG_LEVEL=INFO
cmake --build build
```

Replace `INFO` with `ERROR` or `DEBUG` as needed. If `LOG_LEVEL` is omitted,
it defaults to `DEBUG`.

## Fresh build

To remove the CMake cache, fetched dependencies, and all other generated build
files, run these commands from the `PhotoPainter_RP2350` directory:

```sh
rm -rf build
cmake -S . -B build -DLOG_LEVEL=INFO
cmake --build build
```

The configure step will download nlohmann/json and LVGL again. If you use a
different build directory, remove that directory instead of `build`.

On the first CMake configure for a build directory, CMake fetches
nlohmann/json v3.11.3 and LVGL v8.1.0 into `build/_deps`; their source files do
not need to be kept in `lib/`. The firmware writes a sample object to
`sample.json` at the root of an available SD card during startup.

The NTP client tries each configured server up to three times. Each request
times out after 10 seconds, with a 5-second wait before the next attempt. If
the first six servers time out on all attempts, the last server is first tried
about 4 minutes 30 seconds after the initial request. If it succeeds on its
third attempt, that can take about 5 minutes total; if all servers fail, an
error is logged after about 5 minutes 10 seconds. DNS failures that return
immediately can shorten these times.

## Temporary Wi-Fi scan access point

On startup, the Pico W advertises the `picow_test` access point (password
`password`) for 20 seconds. The serial log prints the connection details. If a
device connects during that window, open `http://192.168.4.1/` in a browser to
view nearby Wi-Fi networks; scans and the page update every 10 seconds. Saved
networks have a **Connect** button. Selecting one attempts to connect with its
stored password while keeping the setup page available; after a successful
connection, the access point and web server shut down and normal startup
continues using those credentials for NTP. A failed attempt leaves the setup
page running so another network can be selected. Captive-portal checks and
other unknown URLs redirect to the scan page. If no device connects within 20
seconds, the access point shuts down and normal PhotoPainter startup continues.
Scan records are grouped by BSSID, keeping the strongest RSSI measurement for
each access point; different BSSIDs sharing an SSID remain separate entries.
Networks with a non-empty saved password are marked **Saved** in the list.
Before serving the page, the firmware creates `save_wifi.json` at the SD-card
root with an empty `saved_wifi` array if it is missing. Existing files are
validated for that array and string `ssid`/`password` fields; invalid files are
left unchanged and reported in the serial log. Validation is limited to 64 KiB.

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