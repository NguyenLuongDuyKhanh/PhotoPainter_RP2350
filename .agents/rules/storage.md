## SD Card and Storage

### SD card interface

The SD card uses `spi0` through the `FatFs_SPI` library (`lib/FatFs_SPI/`). The chip select is `SD_CS_PIN` (GPIO 5). Do not access SPI0 from other code while FatFs has an operation in progress.

**Known issue:** `lib/Config/hw_config.c` previously contained duplicate `.ss_gpio` initializers that overwrote `SD_CS_PIN` with `GPIO_DRIVE_STRENGTH_2MA` (GPIO 0). If SD communication fails unexpectedly, verify that `hw_config.c` sets the chip-select GPIO to `SD_CS_PIN` (5) and not to a drive-strength constant.

### Image directories

| Path on SD | Contents |
| --- | --- |
| `/pic/` | 7-color BMP images displayed by the firmware |
| `/pic_raw/` | Original source images uploaded via the web app (not read by the firmware) |
| `/tools/E-PAPER-ACT/N-color.act` | Waveshare 7-color ACT palette file, required by the browser image converter |
| `/save_wifi.json` | Saved Wi-Fi credentials (see [networking.md](networking.md)) |
| `/cached.json` | Cached NTP epoch for log timestamping across reboots |
| `/sample.json` | Written once at startup to verify SD write access |

Do not rename or relocate `/pic/`; it is the directory scanned in automatic mode (Mode 0 and Mode 1 in `main.c`).

### File list modes

`main.c` defines `Mode` (0, 1, or 2):
- **Mode 0:** Scan `/pic/` and sort filenames alphabetically before display.
- **Mode 1:** Scan `/pic/` without sorting.
- **Mode 2:** Read filenames from `/fileList.txt` on the SD card, one per line.

For Mode 2, `fil2array()` in `examples/run_File.c` reads lines from `fileList.txt`. **Known issue:** lines are not trimmed of CR/LF before use as file paths. Files prepared on Windows will have `\r\n` endings; `\r` becomes part of the filename and causes `f_open` to fail. Trim line endings in the application or prepare `fileList.txt` with Unix line endings.

### BMP validation

The BMP reader in `lib/GUI/GUI_BMPfile.c` validates headers, dimensions, bit depth, compression, row size, and every pixel. Files that fail validation are rejected; the firmware skips to the next file. Keep only firmware-compatible BMPs in `/pic/`. See [display.md](display.md#image-format) for the full format contract.

### SD card logging

`lib/Logger/log.c` writes log lines to files in `/logs/` on the SD card when the card is present. Log files are named `YYYY-MM-DD_HH-MM.log` and rotate at 8 KiB or when the UTC date changes. A numeric suffix distinguishes files created in the same minute. The logger uses the cached NTP epoch from `cached.json` for timestamps until a fresh NTP response arrives.

Log macros: `LOG_ERROR`, `LOG_INFO`, `LOG_DEBUG` (from `lib/Logger/log.h`). These write to both UART and the SD log file. Use these macros; do not use raw `printf` or `serial` output for application logging.

### Filesystem safety

Do not call `powerOff()` while an SD write is in progress. FatFs does not journal; an interrupted write can corrupt a file or the directory. Complete all file operations and call `f_sync` or close files before initiating power-off or entering low-power state.
