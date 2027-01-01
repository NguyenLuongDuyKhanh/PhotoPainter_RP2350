## SD Card and Storage

### SD card interface

The SD card uses `spi0` through the `FatFs_SPI` library (`lib/FatFs_SPI/`). The chip select is `SD_CS_PIN` (GPIO 5). Do not access SPI0 from other code while FatFs has an operation in progress.

**Known issue:** `lib/Config/hw_config.c` previously contained duplicate `.ss_gpio` initializers that overwrote `SD_CS_PIN` with `GPIO_DRIVE_STRENGTH_2MA` (GPIO 0). If SD communication fails unexpectedly, verify that `hw_config.c` sets the chip-select GPIO to `SD_CS_PIN` (5) and not to a drive-strength constant.

### Image directories

| Path on SD | Contents |
| --- | --- |
| `/pic/` | 7-color BMP images displayed by the firmware |
| `/pic_hidden/` | Images temporarily excluded from the gallery; the web app moves files here from `/pic/` and can restore them |
| `/pic_raw/` | Original source images uploaded via the web app (not read by the firmware) |
| `/thumbnails/` | Small BMP previews generated once when a converted BMP is uploaded; names use `<image-stem>.THUMBNAILS` |
| `/tools/E-PAPER-ACT/N-color.act` | Waveshare 7-color ACT palette file, required by the browser image converter |
| `/logs/` | Timestamped log files written by `lib/Logger/log.c` |
| `/configuration.json` | Saved Wi-Fi credentials, cached NTP epoch, Gallery settings, Dashboard cadence, and image index |

Do not rename or relocate `/pic/`; it is the directory scanned in automatic mode (Mode 0 and Mode 1 in `main.c`), so files in `/pic_hidden/` are excluded from those gallery modes. The web app creates `/pic_hidden/` the first time an image is hidden and moves files between these sibling directories without deleting them.

Web uploads create a 120 × 72-bounded thumbnail in `/thumbnails/` after the
converted BMP is saved. The images page streams these small files for visible
and hidden image entries. Moving an image between `/pic/` and `/pic_hidden/`
does not move its thumbnail; deleting a visible BMP also removes its thumbnail.

### configuration.json

`configuration.json` at the SD-card root is the single persistent configuration file. It replaces the former `save_wifi.json` and `cached.json` files. Its schema is:

```json
{
    "saved_wifi": [
        { "ssid": "MyNetwork", "password": "secret" }
    ],
    "ntp_epoch": 1718000000,
    "sleep_interval_s": 60,
    "dashboard_enabled": true,
    "dashboard_images_per_display": 2,
    "dashboard_images_since_display": 0,
    "image_rotation_degrees": 0,
    "pic_index": 1
}
```

The file is managed exclusively by `lib/Configuration/configuration_manager.cpp` and `lib/Logger/log.c`. Do not read or write it from other code.

If `sleep_interval_s` is absent or invalid, the firmware uses
`gallery.default_sleep_interval_s` from `firmware.json` (1–86400 seconds).
This is a build-time fallback; a valid SD-card value takes precedence.
`dashboard_enabled` defaults to `true`; `dashboard_images_per_display` defaults
to `gallery.default_dashboard_images_per_display` in `firmware.json`.
`dashboard_images_since_display` persists the cadence across AON sleep wakes.
Changing Dashboard settings resets this counter, and it resets after each
Dashboard turn. `image_rotation_degrees` defaults to
`gallery.default_image_rotation_degrees` in `firmware.json` and accepts 0 or
180 degrees. It applies to the Dashboard and Wi-Fi setup screens, and is added
to the Gallery BMP's automatic landscape/portrait rotation. Quarter-turn
offsets are not supported because the renderer does not scale images.

**Initialization:** `config_init()` is called during `log_start()` (before cached NTP time is loaded) and also from `serve_scan_page()` before the web server starts. If configuration loading fails during logger startup, it is retried once. If logger startup itself fails while an SD card is present, `main()` retries `config_init()` before displaying screens. If the file is absent, `config_init()` creates it with an empty `saved_wifi` array, `ntp_epoch` of `0`, the build-configured Gallery and Dashboard defaults, the configured image rotation, and `pic_index` of `1`. On a fresh SD card, no manual setup is needed.

**API (declared in `lib/Configuration/configuration_manager.h`):**

| Function | Purpose |
|---|---|
| `config_init()` | Load file into memory; create with defaults if absent. Returns 0 on success. |
| `config_get_ntp_epoch()` | Return cached NTP epoch (0 if not set). |
| `config_save_ntp_epoch(epoch)` | Persist a new NTP epoch. Rewrites the whole file. |
| `config_save_wifi(ssid, password)` | Add or replace a saved credential. Rewrites the whole file. |
| `config_forget_wifi(ssid)` | Remove a credential by SSID. Returns 0 removed, 1 not found, -1 error. |
| `config_save_gallery_settings(...)` | Save Gallery sleep and Dashboard settings together. |
| `config_get_image_rotation_degrees()` | Return the stored rotation offset, or the firmware default. |
| `config_save_image_rotation_degrees(degrees)` | Save an image rotation offset of 0 or 180 degrees. |
| `config_record_displayed_picture(index)` | Persist the next image index and increment Dashboard cadence after a successful picture refresh. |
| `saved_wifi_find_by_ssid(ssid, len, &index)` | Find a credential by SSID bytes. Returns 1 found, 0 not found, -1 error. |
| `saved_wifi_get_credentials(index, ssid, pw, …)` | Copy SSID and password strings for a credential index. |

**Write pattern:** every mutating call rebuilds the JSON document from the in-memory state and overwrites the file using `FA_CREATE_ALWAYS`. An `f_sync` is called before `f_close`. The file never exceeds 64 KiB; reads are rejected above that limit.

**SD mount handling:** when the logger is active (`log_is_active()` returns non-zero), the SD card is already mounted and `mount_card()` is a no-op. When the logger is not yet active (early startup or the logger failed to start), each call mounts and unmounts around the operation.

**NTP epoch in the logger:** `log.c` calls `config_init()` inside `log_start()` to load the cached epoch. After loading, `load_cached_ntp_time()` reads the epoch from `config_get_ntp_epoch()` and activates log timestamping. When a fresh NTP sync occurs, `log_set_ntp_time()` calls `config_save_ntp_epoch()` to persist it. `log.c` does not open `configuration.json` directly; all access goes through the `config_*` API.

### File list modes

`main.c` defines `Mode` (0, 1, or 2):
- **Mode 0:** Scan `/pic/` and sort filenames alphabetically before display.
- **Mode 1:** Scan `/pic/` without sorting.
- **Mode 2:** Read filenames from `/fileList.txt` on the SD card, one per line.

For Mode 2, `fil2array()` in `examples/run_File.c` reads lines from `fileList.txt`. **Known issue:** lines are not trimmed of CR/LF before use as file paths. Files prepared on Windows will have `\r\n` endings; `\r` becomes part of the filename and causes `f_open` to fail. Trim line endings in the application or prepare `fileList.txt` with Unix line endings.

### BMP validation

The BMP reader in `lib/GUI/GUI_BMPfile.c` validates headers, dimensions, bit depth, compression, row size, and every pixel. Files that fail validation are rejected; the firmware skips to the next file. Keep only firmware-compatible BMPs in `/pic/`. See [display.md](display.md#image-format) for the full format contract.

### SD card logging

`lib/Logger/log.c` writes log lines to files in `/logs/` on the SD card when the card is present. Log files are named `YYYY-MM-DD_HH-MM.log` and rotate at 8 KiB or when the UTC date changes. A numeric suffix distinguishes files created in the same minute. The logger loads the cached NTP epoch from `configuration.json` via `config_get_ntp_epoch()` for timestamps until a fresh NTP response arrives.

Log macros: `LOG_ERROR`, `LOG_INFO`, `LOG_DEBUG` (from `lib/Logger/log.h`). These write to both UART and the SD log file. Use these macros; do not use raw `printf` or `serial` output for application logging.

### Filesystem safety

Do not call `powerOff()` while an SD write is in progress. FatFs does not journal; an interrupted write can corrupt a file or the directory. Complete all file operations and call `f_sync` or close files before initiating power-off or entering low-power state.
