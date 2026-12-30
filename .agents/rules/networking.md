## Networking

### Wi-Fi provisioning access point

During startup, the firmware raises a temporary Wi-Fi access point using `lib/pico_w/wifi/ap_scan/wifi_ap_scan.c`. It waits up to 20 seconds for a client to join. If no client joins, it shuts down and continues normal startup.

Default AP credentials are compiled into `wifi_ap_scan.c`:
- SSID: `picow_test`
- Password: `password`
- Device address: `192.168.4.1`

Change `AP_SSID` or `AP_PASSWORD` in `wifi_ap_scan.c` before deploying to a shared or untrusted environment. The dashboard uses plain HTTP (not HTTPS). Do not log credentials or include them in serial output.

### Saved Wi-Fi credentials

Credentials are stored as plaintext in `save_wifi.json` at the SD-card root. The firmware validates JSON files up to 64 KiB. Only entries with a non-empty password are offered as saved networks. The connection code uses WPA2-PSK; SSIDs up to 32 bytes and passwords up to 64 bytes are supported.

Do not write credentials into source files or log them. If `save_wifi.json` is absent, the firmware creates one with an empty `saved_wifi` array.

### NTP client

`lib/pico_w/wifi/ntp_client/` provides the NTP client. It tries each configured server up to three times; each request times out after 10 seconds with a 5-second wait between attempts. All servers failing can take approximately 5 minutes total. NTP failure is non-fatal; the firmware logs the error and continues the photo display flow without a valid wall clock.

After a successful NTP sync, the firmware:
1. Sets the RP2350 AON timer via `rtc_set_system_time_from_ntp()`.
2. Persists the epoch in `/cached.json` for the SD logger.
3. Optionally runs an OTA update if requested.
4. Displays the LVGL clock on the e-paper for `NTP_CLOCK_HOLD_MS`.

### Web dashboard routes

The access-point web server serves these routes while the AP is active:

| Route | Purpose |
| --- | --- |
| `/` | Device status and navigation links |
| `/wifi` | Lists nearby access points and saved networks |
| `/connect.cgi?network=<index>` | Connects using a saved-network credential by index |
| `/images` | Lists `/pic`, previews BMPs, removes files, converts and uploads images |
| `/preview/<generation>-<index>.bmp` | Streams a BMP from the current `/pic` list |
| `/tools/E-PAPER-ACT/N-color.act` | Streams the 7-color ACT palette from the SD card |
| `/delete_image.cgi?id=<index>&generation=<generation>` | Removes a file from `/pic` |
| `POST /upload.cgi` | Receives a converted BMP (max 5 MiB) and writes it to `/pic` |
| `POST /upload_raw.cgi` | Receives the original source image (max 25 MiB) and writes it to `/pic_raw` |
| `/upload.shtml` | Upload result page |

The generation token in preview and delete URLs prevents stale list indexes from acting on wrong files. Do not remove this check.

Both upload routes use `application/octet-stream` with the destination filename in the `X-Filename` header—not multipart form data. The firmware streams uploads directly to the SD card rather than buffering in RAM. Keep the server's `MAX_IMAGE_UPLOAD_SIZE` consistent with the browser's 5 MiB BMP limit in `assets/app.js`.

Sanitized filenames use only letters, digits, periods, underscores, and hyphens, limited to 48 characters. The firmware adds a numeric suffix (`_1`, `_2`, …) independently in `/pic` and `/pic_raw` to avoid overwriting existing files.

### Web content

Editable web sources are under `lib/pico_w/wifi/ap_scan/content/`:
- `index.shtml`, `wifi.shtml`, `images.shtml`, `upload.shtml` — pages with SSI placeholders
- `assets/web.css` — styles
- `assets/app.js` — dashboard behavior and browser upload limits
- `assets/image_converter.js` — client-side 7-color BMP conversion using the ACT palette

The Pico SDK HTTP content generator embeds these into the firmware from the source list in `lib/pico_w/wifi/ap_scan/CMakeLists.txt`. Edit source files; do not edit `build/.../generated/pico_fsdata.inc`. Rebuild with `cmake --build build --target epd -j4` after changing content files.

The browser converts images to 7-color BMP locally before upload. It fetches the ACT palette from the device at `/tools/E-PAPER-ACT/N-color.act`; a missing or malformed file blocks conversion. Keep `0:/tools/E-PAPER-ACT/N-color.act` on the SD card.

Client-side conversion settings (orientation, fit, brightness, contrast, saturation, dithering) are defined in `images.shtml` and `image_converter.js`. Keep the browser's output validation consistent with the firmware's BMP reader requirements in [display.md](display.md#image-format).
