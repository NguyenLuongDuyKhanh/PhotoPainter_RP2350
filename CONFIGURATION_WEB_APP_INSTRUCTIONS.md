# PhotoPainter Web App and Configuration

This guide covers the temporary Wi-Fi setup access point, its local web
dashboard, saved-network configuration, and the browser-side image conversion
and SD-card workflow. The access point and web server are provided by the
Pico 2 W firmware; the web pages are not hosted by an external service.

For general CMake setup, the NTP/RTC low-power cycle, display DMA, and BMP
reader troubleshooting, see [BUILD_INSTRUCTION.md](./BUILD_INSTRUCTION.md).

## Starting the setup access point

During startup, the e-paper displays QR codes for joining the setup network and
opening the dashboard, along with manual connection details. The current
firmware defaults are:

| Setting | Default |
| --- | --- |
| Access-point SSID | `picow_test` |
| Access-point password | `password` |
| Device address | `192.168.4.1` |
| Initial client wait | 20 seconds |

These values are read from `wifi.ap_ssid` and `wifi.ap_password` in
[`firmware.json`](./firmware.json) at CMake configure time and compiled into
the firmware. Change those fields, then reconfigure and rebuild the firmware.
The current password is a simple development default; change it before using
the device in a shared or otherwise untrusted environment. The
dashboard uses HTTP, not HTTPS.

The firmware waits up to 20 seconds for a client to join. If no client joins,
it shuts down the access point and continues normal startup. After a client
joins and the dashboard is serving, it remains available until a saved Wi-Fi
network is selected successfully or the device is restarted.

Connect a phone or computer to the setup network and open
`http://192.168.4.1/`. Captive-portal checks and unknown paths are directed to
the home page. The dashboard shows the access-point SSID and address and links
to the Wi-Fi and image pages.

## Dashboard pages and routes

| Page or route | Purpose |
| --- | --- |
| `/` | Device status plus Gallery sleep and Dashboard settings, with links to the Wi-Fi and image pages. |
| `/settings.cgi` | Saves Gallery sleep time, Dashboard on/off, and the number of pictures between Dashboard turns to `configuration.json`. |
| `/wifi` | Lists nearby access points and offers **Connect** for saved networks. Results refresh every 10 seconds. |
| `/connect.cgi?network=<index>` | Requests a connection using a saved-network index. Credentials are not sent in the URL. |
| `/images` | Lists images to display in `/pic` and hidden images in `/pic_hidden`, with cached thumbnails; previews, removes, hides, restores, and uploads images. |
| `/preview/<generation>-<index>.bmp` | Streams a BMP selected from the current `/pic` list. Preview links are valid only for the current list generation. |
| `/thumbnail/<generation>-<index>.bmp` | Streams a cached thumbnail for a BMP in the current `/pic` list. |
| `/thumbnail_hidden/<generation>-<index>.bmp` | Streams a cached thumbnail for a BMP in the current `/pic_hidden` list. |
| `/tools/E-PAPER-ACT/N-color.act` | Streams the live 772-byte Waveshare palette from `0:/tools/E-PAPER-ACT/N-color.act` on the SD card. |
| `/delete_image.cgi?id=<index>&generation=<generation>` | Removes the selected file from `/pic`; the generation prevents stale list indexes from deleting a different file. |
| `/hide_image.cgi?id=<index>&generation=<generation>` | Moves the selected file from `/pic` to `/pic_hidden`. |
| `/show_image.cgi?id=<index>&generation=<generation>` | Moves the selected file from `/pic_hidden` back to `/pic`. |
| `POST /upload.cgi` | Receives the converted BMP as a raw byte stream and writes it to `/pic`. |
| `POST /upload_raw.cgi` | Receives the original image as a raw byte stream and writes it to `/pic_raw`. |
| `/upload.shtml` | Displays the result of an image upload. |

The Wi-Fi scanner groups results by BSSID, retaining the strongest RSSI seen
for each BSSID. It keeps up to 32 scan results; additional access points are
reported as omitted. Access points with different BSSIDs remain separate even
when they use the same SSID.

The image lists display up to 32 files in each folder. BMPs with a cached
thumbnail show it beside their entry. BMPs in `/pic` also have a **Preview**
button for the full-size image; other file types can be listed and removed or
hidden but are not previewed by the dashboard. Both lists use a shared
generation token so a stale index cannot move or remove a different file.

The Home page can disable the e-paper Dashboard or set how many successfully
displayed Gallery pictures occur between Dashboard turns. Its default cadence
comes from `gallery.default_dashboard_images_per_display` in
`firmware.json` (default 2); the chosen enable state and cadence are stored in
`configuration.json`. A Dashboard turn lasts for the configured Gallery sleep
interval. It is skipped until NTP has set the AON clock.

## Saved Wi-Fi networks

Saved credentials are read from `save_wifi.json` at the root of the SD card.
The dashboard does not add or edit credentials; prepare this file on the SD
card. For example:

```json
{
  "saved_wifi": [
    {
      "ssid": "MyNetwork",
      "password": "MyNetworkPassword"
    }
  ]
}
```

Each entry must be an object with string `ssid` and `password` fields. The
firmware validates JSON files up to 64 KiB. If the file is absent, it creates
one with an empty `saved_wifi` array. Invalid files are left unchanged and
reported in the serial log. Credentials are stored as plaintext on the SD
card; protect the card accordingly.

Only entries with a non-empty password are offered as saved networks. The
current connection code uses WPA2-PSK, and its output buffers support SSIDs up
to 32 bytes and passwords up to 64 bytes. Select **Connect** beside a saved
network to attempt a connection. A failed connection leaves the setup page
available and reports failure; a successful connection shuts down the access
point and web server and continues normal startup. The firmware then uses the
selected credentials for its NTP attempt. NTP failure does not prevent the
normal photo flow; see [BUILD_INSTRUCTION.md](./BUILD_INSTRUCTION.md) for NTP
timeouts and low-power behavior.

## Image conversion and upload

### Input and browser processing

On `/images`, choose a BMP, JPEG, PNG, WebP, GIF, or AVIF file. The format must
be supported by the browser being used. The selected file is decoded and
converted locally in that browser. After the converted BMP is saved
successfully, the browser also uploads the original file bytes to the device.

The browser fetches `/tools/E-PAPER-ACT/N-color.act` from the SD card when the
page loads. This must be Waveshare's seven-color `N-color.act` file (772 bytes,
seven active colors, no transparent entry). The browser uses its active colors
and their table order for palette mapping. A missing, malformed, or
incompatible file blocks conversion; there is no hardcoded palette fallback.
Keep the file at `0:/tools/E-PAPER-ACT/N-color.act` on the FAT32 card.

The browser enforces these source-image limits:

- Maximum source file size: 25 MiB.
- Maximum decoded dimensions: 25 megapixels.

The pixel-count check happens after the browser has decoded the image, so
unusually large compressed images may still use significant memory briefly.
Unsupported or undecodable files produce an error in the page.

Conversion settings on the page are:

- **Orientation:** Automatic chooses landscape when the source is wider than
  it is tall; otherwise it chooses portrait. Landscape is 800 × 480 and
  portrait is 480 × 800. The user can override automatic orientation.
- **Fit:** **Fill and crop** scales to cover the target and crops the excess.
  **Fit with white padding** scales to fit inside the target and fills the
  remaining area with white.
- **Brightness and contrast:** Each ranges from -100 to +100; both default to
  0. **Saturation** ranges from 0% to 200% and defaults to 100%.
- **Dithering:** Standard left-to-right Floyd–Steinberg is the default, using
  the loaded ACT palette. **Serpentine Floyd–Steinberg** alternates scan
  direction on each row. **None** selects direct nearest-palette mapping
  without error diffusion.
- **Transparency:** Transparent source areas are composited onto white.

Adjustments are applied to the fitted RGB image before palette quantization.
Serpentine mode is ignored when dithering is set to **None**. The browser
exports the quantized pixels directly as BMP; it does not create an
intermediate GIF. Before upload, it validates the BMP headers, dimensions,
24-bit uncompressed format, byte count, and every pixel against the ACT
palette. Validation is mandatory; an invalid result is not uploaded.

The firmware supports these seven display colors. The order used for
quantization comes from the live ACT file, not this table:

| Color | RGB |
| --- | --- |
| Black | `(0, 0, 0)` |
| White | `(255, 255, 255)` |
| Green | `(0, 255, 0)` |
| Blue | `(0, 0, 255)` |
| Red | `(255, 0, 0)` |
| Yellow | `(255, 255, 0)` |
| Orange | `(255, 128, 0)` |

The result is an uncompressed 24-bit BMP (`BI_RGB`) with standard bottom-up
BMP row ordering. At either supported target size, the output is 1,152,054
bytes. Photoshop's Save for Web color table and diffusion workflow is
implemented in the browser using the SD-card ACT and Floyd–Steinberg error
diffusion, with the quantized RGB pixels written directly to BMP.

### Upload and SD-card behavior

The browser first posts the converted BMP bytes to `/upload.cgi`, then posts
the unchanged original file bytes to `/upload_raw.cgi`. Both requests use
`application/octet-stream` with the destination name in the `X-Filename`
header. These are raw file bodies, not multipart form uploads. The Pico
validates the filenames and sizes; the converted BMP may be at most 5 MiB and
the original may be at most 25 MiB. The firmware streams each upload to the SD
card rather than buffering the entire file in RAM.

The converted output uses a sanitized version of the source name and a `.bmp`
extension. The original keeps its source extension; both names use only
letters, digits, periods, underscores, and hyphens and are limited to 48
characters. Existing files are not overwritten; the server tries numeric
suffixes such as `_1` and `_2`. BMP names are also checked against
`/pic_hidden` so the shared thumbnail filename remains unique. The firmware
creates `/pic_raw` and `/thumbnails` when needed. After saving the converted
BMP, it samples the BMP into a small 24-bit thumbnail bounded to 120 × 72
pixels and saves it once as `/thumbnails/<image-stem>.THUMBNAILS`. The images
page reads the thumbnail instead of the full-size BMP for each list entry.
Moving an image between `/pic` and `/pic_hidden` keeps the same thumbnail;
removing a visible BMP also removes its thumbnail. Incomplete upload files
are removed when possible. Existing BMPs are not converted again when the page
loads; upload them again to create their cached thumbnails.

The page reports success only after both files are saved. If the BMP is saved
but the original upload fails, the BMP remains usable in `/pic` and the page
reports that the original was not saved. `/pic_raw` files are not listed,
previewed, or removable from the current web page; access the SD card directly
to retrieve or remove them. Each upload uses additional SD-card space for the
original image (up to 25 MiB) as well as the converted BMP.

The BMP reader accepts uncompressed 24-bit BMPs at exactly 800 × 480 or
480 × 800, with only the seven supported colors. It handles standard
bottom-up and top-down BMP rows and rejects malformed, truncated, or
out-of-palette files. The reader does not decode JPEG, PNG, or other source
formats from the SD card; conversion happens in the browser before upload.
For further display-format details, see the SD-card image section in
[BUILD_INSTRUCTION.md](./BUILD_INSTRUCTION.md).

Keep the Waveshare `N-color.act` file at `0:/tools/E-PAPER-ACT/N-color.act`.
macOS hidden files should not be placed in `/pic`; see the PhotoPainter
picture-production guide if the device's file list becomes stuck.

## Web asset development and configuration

Editable web sources are under
[`lib/pico_w/wifi/ap_scan/content/`](./lib/pico_w/wifi/ap_scan/content/):

- `index.shtml`, `wifi.shtml`, `images.shtml`, and `upload.shtml` define the
  pages.
- `assets/web.css`, `assets/app.js`, and `assets/image_converter.js` define
  styling, dashboard behavior, and local image conversion.
- The SSI placeholders in the pages are filled by the firmware with current
  scan results, file lists, addresses, and operation statuses.

The content files are embedded by the source list in
[`ap_scan/CMakeLists.txt`](./lib/pico_w/wifi/ap_scan/CMakeLists.txt), using
the Pico SDK HTTP content generator. Edit source files and rebuild; do not
edit the generated `build/lib/pico_w/wifi/ap_scan/generated/pico_fsdata.inc`.
For example, from the project root:

```sh
cmake --build build --target epd -j4
```

The AP SSID, password, initial client wait, scan interval, list limits, and
server upload limit are defined in
[`wifi_ap_scan.c`](./lib/pico_w/wifi/ap_scan/wifi_ap_scan.c). Browser-side
source-size and image-conversion settings are in
[`assets/app.js`](./lib/pico_w/wifi/ap_scan/content/assets/app.js) and
[`assets/image_converter.js`](./lib/pico_w/wifi/ap_scan/content/assets/image_converter.js);
the selectable options are in
[`images.shtml`](./lib/pico_w/wifi/ap_scan/content/images.shtml). Keep the
browser's 5 MiB final-output limit consistent with the server's
`MAX_IMAGE_UPLOAD_SIZE`.
