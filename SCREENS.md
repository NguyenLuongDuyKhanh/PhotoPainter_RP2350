# PhotoPainter Screens

The firmware displays three distinct screens on the 7.3-inch 7-color e-paper panel (800 × 480 px).
The rotation configured by `gallery.default_image_rotation_degrees` in
`firmware.json`, or overridden by `image_rotation_degrees` in
`configuration.json`, applies to all three screens.

---

## Configuration Screen

**When it appears:** at every boot, before any Wi-Fi connection is established.

The device starts its own Wi-Fi access point and renders this screen to guide the user through provisioning. The screen is drawn by `display_wifi_ap_setup()` in `lib/GUI/wifi_ap_setup_display.c` and triggered from `main.c` via the `show_wifi_ap_setup()` callback passed to `wifi_ap_scan_wait_for_client()`.

**Layout (left → right):**

| Region | Content |
|---|---|
| Top bar | "PhotoPainter Wi-Fi setup" heading |
| Left column | QR code that encodes the AP's Wi-Fi credentials (`WIFI:T:WPA;S:…;P:…;;`) so a phone can join the network by scanning |
| Centre column | AP SSID and password printed in plain text |
| Right column | QR code for `http://<ip>/` — the setup web page |
| Bottom rows | Instructions: keep the phone on the AP network while selecting a saved home network; the page rescans nearby networks every 10 seconds |

The user scans the left QR code to join the AP, then scans or types the right QR code URL to open the setup dashboard and pick a home Wi-Fi network.

---

## Dashboard

**When it appears:** when enabled, after the configured number of successfully displayed Gallery pictures. The default cadence is set by `gallery.default_dashboard_images_per_display` in `firmware.json`; the Home page can override it in `configuration.json`. It remains visible for the configured Gallery sleep interval before the next Gallery wake.

The screen is drawn by `display_ntp_clock()` in `lib/GUI/lvgl_clock.c`. It uses LVGL to render the current time, adjusted to Vietnam time (UTC+7), on a white background with the Montserrat 48 font centered on the panel.

**Layout:**

- White background, full panel.
- Current time in `HH:MM` format, black text, centered.

The AON clock keeps time between Gallery wakes after NTP synchronization. If
the clock has never been set by NTP, the scheduled Dashboard turn is skipped
and Gallery continues.

---

## Gallery

**When it appears:** on each Gallery wake unless a scheduled Dashboard turn is due and the AON clock is valid. Displaying a Dashboard turn does not advance the image index; the next wake resumes the Gallery rotation.

The screen is driven by `run_display()` in `main.c`, which calls `EPD_7in3f_display_BMP()` (`examples/EPD_7in3f_test.c`). That function mounts the SD card, loads the next BMP file from the rotation list built by `setFilePath()`, and pushes it to the display.

**Image requirements:**

- Uncompressed 24-bit BMP, 800 × 480 or 480 × 800 pixels.
- Colors must be one of the seven palette entries the display supports (black, white, green, blue, red, yellow, orange). Any color outside the palette is mapped to the nearest match.

**Rotation:** the firmware scans the SD card for BMP files (Mode 0 sorts them, Mode 1 does not, Mode 2 reads a hand-written `fileList.txt`). After showing one image the device powers off and sets the RTC alarm; on the next wake it advances to the next file in the list.

If no SD card is present `run_display()` skips the BMP call and the panel retains whatever was last drawn.
