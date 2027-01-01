## Networking

### Wi-Fi provisioning access point

During startup, the firmware raises a temporary Wi-Fi access point using `lib/pico_w/wifi/ap_scan/wifi_ap_scan.c`. It waits up to 20 seconds for a client to join. If no client joins, it shuts down and continues normal startup.

Default AP credentials are configured in `firmware.json` and compiled at build time:
- SSID: `picow_test`
- Password: `password`
- Device address: `192.168.4.1`

Change `wifi.ap_ssid` or `wifi.ap_password` in `firmware.json` before deploying to a shared or untrusted environment. CMake validates the SSID and password lengths. The dashboard uses plain HTTP (not HTTPS). Do not log credentials or include them in serial output.

### Saved Wi-Fi credentials

Credentials are stored in `configuration.json` at the SD-card root under the `saved_wifi` array (see [Storage — configuration.json](#configurationjson)). Only entries with a non-empty password are loaded into memory. The connection code uses WPA2-PSK for secured networks and `CYW43_AUTH_OPEN` for open networks. SSIDs up to 32 bytes and passwords up to 64 bytes are supported.

Do not write credentials into source files or log them.

### Wi-Fi scan page — joining a new network

When a user taps **Join** on the Wi-Fi page, the browser opens an inline password overlay. Submitting sends `GET /join.cgi?ssid=<percent-encoded>&password=<percent-encoded>`. The firmware:

1. Attempts `cyw43_arch_wifi_connect_timeout_ms` with a 15-second timeout.
2. If connection fails, sets `JOIN_STATUS_WRONG_PASSWORD`, logs the error, and keeps the AP running. The browser shows a red toast.
3. If connection succeeds, runs an internet check by calling `dns_gethostbyname("connectivity.gstatic.com", …)` with an 8-second timeout.
4. Saves the credential to `configuration.json` via `config_save_wifi()` regardless of internet check result.
5. Starts the mDNS responder (see [mDNS hostname](#mdns-hostname)).
6. Sets `JOIN_STATUS_CONNECTED` (internet present) or `JOIN_STATUS_NO_INTERNET` and signals `ap_should_stop`.
7. Waits 2 seconds for the browser to fetch the status, then tears down the AP.

The browser polls `wifi.shtml` every second, reads a hidden JSON status block (`<script id="wifi-status-data">`), and shows a toast:
- **Connected with internet** (green): redirects to `http://photopainter.local/` after 3 s.
- **Connected, no internet** (orange): redirects to `http://photopainter.local/` after 4 s.
- **Wrong password** (red): stays on the page, 8-second toast.

The join state machine uses these variables in `wifi_ap_scan.c`: `join_requested`, `join_ssid[33]`, `join_password[65]`, `join_status` (`join_status_t` enum), `join_status_message[256]`.

### Wi-Fi scan page — connecting with a saved credential

Saved networks show a **Connect** button that submits `GET /connect.cgi?network=<credential_index>`. On success the AP tears down and `wifi_ap_scan_wait_for_client()` returns `true`, passing the SSID and password back to `main.c` for the NTP flow.

### Wi-Fi scan page — forgetting a saved network

Saved networks also show a **Forget** button. Clicking it confirms with a browser dialog, then sends `GET /forget.cgi?ssid=<percent-encoded>`. The firmware calls `config_forget_wifi(ssid)` on the next poll-loop iteration, removes the entry from memory and rewrites `configuration.json`. The page reloads automatically.

The forget state uses `forget_requested` and `forget_ssid[33]` in `wifi_ap_scan.c`.

### mDNS hostname

After a successful `join.cgi` or `connect.cgi` connection, the firmware calls `start_mdns()` which:

```c
mdns_resp_init();
mdns_resp_add_netif(&cyw43_state.netif[CYW43_ITF_STA], "photopainter");
mdns_resp_add_service(..., "_http", DNSSD_PROTO_TCP, 80, NULL, NULL);
```

This registers `photopainter.local` on the STA interface. Other devices on the same network can reach the web app at `http://photopainter.local/` without knowing the IP address.

mDNS requires three compile-time defines, set in `CMakeLists.txt` and `lib/pico_w/wifi/access_point/lwipopts.h`:
- `LWIP_MDNS_RESPONDER=1`
- `LWIP_IGMP=1`
- `LWIP_NUM_NETIF_CLIENT_DATA=1`

The CMakeLists.txt `target_compile_definitions(epd PRIVATE …)` propagates these to all translation units including the lwIP mDNS source files. The `pico_lwip_mdns` library is linked via `picow_ap_scan`'s `target_link_libraries(INTERFACE pico_lwip_mdns)` in `lib/pico_w/wifi/ap_scan/CMakeLists.txt`.

Do not remove these defines or the `pico_lwip_mdns` link entry; removing them will produce undefined-reference link errors for `mdns_resp_init`, `mdns_resp_add_netif`, and `mdns_resp_add_service`.

### Wi-Fi scan page — signal strength icons

The HTML for each network entry uses a 4-arc inline SVG icon generated in `finish_scan()` via `append_signal_icon(bars)`. Bars are computed from RSSI by `rssi_to_bars()`:

| RSSI (dBm) | Bars |
|---|---|
| ≥ −55 | 4 |
| ≥ −65 | 3 |
| ≥ −75 | 2 |
| ≥ −85 | 1 |
| < −85 | 0 |

The dBm value is not shown to the user.

### NTP client

`lib/pico_w/wifi/ntp_client/` provides the NTP client. It tries each configured server up to three times; each request times out after 10 seconds with a 5-second wait between attempts. All seven servers failing can take approximately 5 minutes with the default list; longer lists can take proportionally longer (up to approximately 12 minutes for 16 servers). NTP failure is non-fatal; the firmware logs the error and continues the photo display flow without a valid wall clock.

The ordered server list is configured by `ntp.servers` in `firmware.json`.
CMake validates 1–16 hostnames and compiles them into the firmware. The NTP
client tries each hostname in array order before reporting failure. After
editing `firmware.json`, reconfigure and rebuild the firmware before flashing.

After a successful NTP sync, the firmware:
1. Sets the RP2350 AON timer via `rtc_set_system_time_from_ntp()`.
2. Persists the epoch in `configuration.json` via `config_save_ntp_epoch()`.
3. Optionally runs an OTA update if requested.
4. Makes the AON wall clock available for a scheduled Dashboard turn during Gallery cycling.

### Web dashboard routes

The access-point web server serves these routes while the AP is active:

| Route | Purpose |
| --- | --- |
| `/` | Device status and navigation links |
| `/wifi` | Lists nearby access points and saved networks |
| `/connect.cgi?network=<index>` | Connects using a saved-network credential by index |
| `/join.cgi?ssid=<enc>&password=<enc>` | Connects to a new network with the supplied password |
| `/forget.cgi?ssid=<enc>` | Removes a saved credential from `configuration.json` |
| `/images` | Lists images to display from `/pic` and hidden images from `/pic_hidden`; previews, removes, hides, and restores files |
| `/preview/<generation>-<index>.bmp` | Streams a BMP from the current `/pic` list |
| `/thumbnail/<generation>-<index>.bmp` | Streams the cached thumbnail for a BMP in the current `/pic` list |
| `/thumbnail_hidden/<generation>-<index>.bmp` | Streams the cached thumbnail for a BMP in the current `/pic_hidden` list |
| `/tools/E-PAPER-ACT/N-color.act` | Streams the 7-color ACT palette from the SD card |
| `/delete_image.cgi?id=<index>&generation=<generation>` | Removes a file from `/pic` |
| `/hide_image.cgi?id=<index>&generation=<generation>` | Moves a file from `/pic` to `/pic_hidden` |
| `/show_image.cgi?id=<index>&generation=<generation>` | Moves a file from `/pic_hidden` to `/pic` |
| `POST /upload.cgi` | Receives a converted BMP (max 5 MiB), writes it to `/pic`, and creates its cached thumbnail in `/thumbnails` |
| `POST /upload_raw.cgi` | Receives the original source image (max 25 MiB) and writes it to `/pic_raw` |
| `/upload.shtml` | Upload result page |

CGI parameters that contain user-supplied strings (SSID, password) are percent-encoded by the browser and decoded in the C handler by `url_decode()` in `wifi_ap_scan.c` before use. A shared generation token covers the displayed and hidden image lists, so preview, delete, hide, and show URLs cannot use a stale index from either list. Do not remove this check.

Both upload routes use `application/octet-stream` with the destination filename in the `X-Filename` header—not multipart form data. The firmware streams uploads directly to the SD card rather than buffering in RAM. Keep the server's `MAX_IMAGE_UPLOAD_SIZE` consistent with the browser's 5 MiB BMP limit in `assets/app.js`.

Sanitized filenames use only letters, digits, periods, underscores, and hyphens, limited to 48 characters. The firmware adds a numeric suffix (`_1`, `_2`, …) to avoid overwriting existing files; BMP names are also checked against `/pic_hidden` to keep shared thumbnail names unique.

### SSI tags

| Index | Tag | Returns |
|---|---|---|
| 0 | `networks` | HTML `<li>` list of scan results |
| 1 | `connection` | Connection status string |
| 2 | `upload_result` | Upload status string |
| 3 | `ap_ssid` | AP SSID string |
| 4 | `ap_ip` | AP IP address string |
| 5 | `files` | HTML `<li>` list of `/pic` files |
| 6 | `action` | File action result string |
| 7 | `wifi_status` | JSON `{"status":"…","message":"…"}` for join polling |
| 8 | `sleep_secs` | Current gallery sleep interval in seconds |
| 9 | `firmware_version` | Compiled firmware semantic version |
| 10 | `hidden` | HTML `<li>` list of `/pic_hidden` files |

Tag 7 (`wifi_status`) is embedded in `wifi.shtml` inside `<script id="wifi-status-data" type="application/json">`. The browser reads it by parsing the page HTML rather than a separate XHR endpoint.

### Web content

Editable web sources are under `lib/pico_w/wifi/ap_scan/content/`:
- `index.shtml`, `wifi.shtml`, `images.shtml`, `upload.shtml` — pages with SSI placeholders
- `assets/web.css` — styles, including signal icon, overlay, toast, and network action button rules
- `assets/app.js` — dashboard behavior, Wi-Fi page interaction (join overlay, forget, status polling), and browser upload limits
- `assets/image_converter.js` — client-side 7-color BMP conversion using the ACT palette

The Pico SDK HTTP content generator embeds these into the firmware from the source list in `lib/pico_w/wifi/ap_scan/CMakeLists.txt`. Edit source files; do not edit `build/.../generated/pico_fsdata.inc`. Rebuild with `cmake --build build --target epd -j4` after changing content files.

The browser converts images to 7-color BMP locally before upload. It fetches the ACT palette from the device at `/tools/E-PAPER-ACT/N-color.act`; a missing or malformed file blocks conversion. Keep `0:/tools/E-PAPER-ACT/N-color.act` on the SD card.

Client-side conversion settings (orientation, fit, brightness, contrast, saturation, dithering) are defined in `images.shtml` and `image_converter.js`. Keep the browser's output validation consistent with the firmware's BMP reader requirements in [display.md](display.md#image-format).
