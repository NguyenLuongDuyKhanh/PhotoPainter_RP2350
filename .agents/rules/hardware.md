## Hardware Specifications

### Target hardware

- **MCU:** RP2350 (Raspberry Pi Pico 2 W), dual-core ARM Cortex-M33 or dual-core RISC-V Hazard3 @ up to 150 MHz
- **RAM:** 520 KB on-chip SRAM. No PSRAM. All buffers must fit within on-chip memory.
- **Flash:** 4 MB QSPI NOR flash on the Pico 2 W module. The OTA A/B partition table reserves two 1744 KiB application slots; see [ota.md](ota.md).
- **Wi-Fi:** CYW43439 (802.11 b/g/n), accessed through the Pico SDK `pico_cyw43_arch` API.

### Pin assignments

All GPIO assignments are defined in [`lib/Config/DEV_Config.h`](../../lib/Config/DEV_Config.h). Do not hardcode pin numbers elsewhere; reference these constants.

| Constant | GPIO | Function |
| --- | --- | --- |
| `EPD_SPI_PORT` | — | `spi1` (e-paper) |
| `SD_SPI_PORT` | — | `spi0` (SD card) |
| `RTC_I2C_PORT` | — | `i2c1` (PCF85063 RTC) |
| `EPD_RST_PIN` | 12 | e-paper reset |
| `EPD_DC_PIN` | 8 | e-paper data/command |
| `EPD_CS_PIN` | 9 | e-paper chip select |
| `EPD_BUSY_PIN` | 13 | e-paper busy signal |
| `EPD_CLK_PIN` | 10 | e-paper SPI clock |
| `EPD_MOSI_PIN` | 11 | e-paper SPI MOSI |
| `SD_CS_PIN` | 5 | SD card chip select |
| `SD_CLK_PIN` | 2 | SD card SPI clock |
| `SD_MOSI_PIN` | 3 | SD card SPI MOSI |
| `SD_MISO_PIN` | 4 | SD card SPI MISO |
| `RTC_SDA` | 14 | RTC I2C data |
| `RTC_SCL` | 15 | RTC I2C clock |
| `RTC_INT` | 6 | RTC interrupt |
| `EPD_POWER_EN` | 16 | e-paper power enable |
| `CHARGE_STATE` | 17 | battery charge state |
| `BAT_OFF` | 18 | battery cutoff |
| `BAT_STATE` | 19 | battery state |
| `LED_ACT` | 25 | activity LED |
| `LED_PWR` | 26 | power LED (V2 hardware) |
| `VBUS` | 24 | USB VBUS detect |
| `Power_Mode` | 23 | power mode select |
| `VBAT` | 29 | battery voltage ADC |

### Bus sharing

The e-paper uses `spi1` and the SD card uses `spi0`; they are on separate SPI peripherals and can operate independently without bus arbitration. Do not share these buses or move devices between them without updating all dependent drivers.

The PCF85063 RTC uses `i2c1`; the MPU6050 accelerometer (optional diagnostic, not part of the main display flow) also uses `i2c1` via `RTC_I2C_PORT`. Both devices share the same I2C port.

### Memory and resource constraints

The RP2350 has 520 KB of on-chip SRAM. The 7-color 800×480 display uses 4 bits per pixel, so each full-frame image buffer is 192,000 bytes (800 × 480 × 4 / 8). Budget active allocations carefully to leave headroom for the lwIP stack (~20–30 KB during Wi-Fi), FatFs, and task stacks.

- Keep local function variables small. For large temporary buffers (e.g. BMP row scratch), use static or heap allocation, not the stack.
- Avoid allocating a second full display buffer simultaneously. The DMA transfer reads from the single frame buffer; do not resize or reallocate it during a transfer.
- lwIP and the web server add significant RAM use during Wi-Fi operation. Measure heap headroom with Wi-Fi active if adding new allocations to the network paths.

### Power control

`powerOff()` in `DEV_Config.c` asserts `BAT_OFF` to cut battery power. This is called at the end of the main loop before entering the RP2350 P-state low-power cycle. `EPD_POWER_EN` enables the 3.3 V rail to the e-paper; it must be asserted before SPI communication and de-asserted when the display is idle to save power.

Do not add calls to `powerOff()` in error paths without ensuring all SD and display operations are cleanly finished; an abrupt power cut during an SD write can corrupt the filesystem.
