## E-Paper Display

### Hardware

The display is a Waveshare 7.3-inch 7-color e-paper panel (800 × 480). Its driver is `lib/e-Paper/EPD_7in3f.c`. The display connects on `spi1` using the pins defined in [`lib/Config/DEV_Config.h`](../../lib/Config/DEV_Config.h).

### 7-color palette

The panel supports exactly seven colors. BMP images must use only these exact RGB values:

| Color | R | G | B |
| --- | --- | --- | --- |
| Black | 0 | 0 | 0 |
| White | 255 | 255 | 255 |
| Green | 0 | 255 | 0 |
| Blue | 0 | 0 | 255 |
| Red | 255 | 0 | 0 |
| Yellow | 255 | 255 | 0 |
| Orange | 255 | 128 | 0 |

Any other RGB value is rejected by the BMP reader in `lib/GUI/GUI_BMPfile.c`. Pixel data is packed as 4 bits per pixel (two pixels per byte) in the frame buffer.

### Image format

The BMP reader (`GUI_ReadBmp_RGB_7Color`) accepts:
- Uncompressed 24-bit BMP (`BI_RGB`, `biBitCount == 24`, `biCompression == 0`)
- Dimensions: exactly 800 × 480 (landscape) or 480 × 800 (portrait)
- Both standard bottom-up and top-down row ordering
- Only the seven exact palette colors above

It rejects compressed BMPs, 32-bit BMPs, wrong dimensions, and any pixel outside the seven-color palette. Do not change the validation logic to accept other formats without also updating the web app's client-side validator to match; the two must stay consistent.

### DMA transfer

The driver transfers the packed 4-bit frame buffer (192,000 bytes) to the display controller using the Pico SDK DMA API over `spi1`. The transfer uses the `SPI1_TX` DREQ and runs with chip select held for the full burst. The driver waits for both the DMA transfer and the SPI peripheral to finish before issuing the display refresh command.

`hardware_dma` is linked by the `ePaper` target in `lib/e-Paper/CMakeLists.txt`. Do not introduce a second concurrent DMA channel on `spi1` without coordinating with this transfer.

### Display timing

E-paper refresh is slow (typically 1–2 seconds for a full color update). Do not call display functions from time-sensitive code paths. The display controller must receive the full image before the refresh command is issued; the driver enforces this with the DMA completion wait.

### LVGL clock overlay

`lib/GUI/lvgl_clock.c` renders a time display (`HH:MM`) using LVGL v8.1.0 on the e-paper for a scheduled Dashboard turn. The turn occurs after the configured number of successfully displayed Gallery pictures when `dashboard_enabled` is true and the AON clock has valid NTP time. It holds for the configured Gallery sleep interval from `config_get_sleep_interval_s()`. LVGL is configured with `LV_FONT_MONTSERRAT_48=1` and `LV_CONF_SKIP` (custom `lv_conf.h`-less build). Do not change LVGL version without verifying clock rendering and all LVGL API call sites.
The Dashboard uses `config_get_image_rotation_degrees()` for the same 0°/180° rotation override as Gallery images.

### Wi-Fi setup display

`lib/GUI/wifi_ap_setup_display.c` renders QR codes and connection details on the e-paper during the Wi-Fi provisioning step. It is called once during startup; do not call it after the access point has started serving clients, as the e-paper is then idle.
The setup screen uses `config_get_image_rotation_degrees()` so its QR codes and text follow the configured display rotation.
