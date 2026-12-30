# PhotoPainter RP2350 agent instructions

The root `AGENTS.md` is the always-loaded policy and decision router. Detailed repository facts live in `rules/`. Inspect the relevant code first, then use the routing table in `AGENTS.md` to find the right rule file. Read only the sections relevant to the decision being changed.

## Rules

- `environment.md`: CMake build system, Pico SDK, build flags, and local configuration
- `hardware.md`: RP2350 and Pico 2 W hardware specs, pin assignments, SPI/I2C buses, memory constraints, and power GPIO
- `display.md`: 7.3-inch e-paper driver, 7-color BMP format, DMA transfer, and display timing
- `storage.md`: SD card, FatFs, BMP image management, logging, and file naming rules
- `networking.md`: Wi-Fi provisioning access point, NTP client, web dashboard routes, image upload, and web content assets
- `ota.md`: OTA update flow, A/B partition table, firmware versioning, and release publication
- `power.md`: RTC (PCF85063), AON timer, low-power P-state cycle, and wake behavior
- `coding-standards.md`: C conventions, logging macros, error handling, and memory safety
- `git-workflow.md`: branch naming, commit format, and publication controls
