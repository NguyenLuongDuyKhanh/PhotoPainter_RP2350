# PhotoPainter RP2350 agent guide

PhotoPainter is firmware for a Waveshare 7.3-inch 7-color e-paper display driven by a Raspberry Pi Pico 2 W (RP2350). Its primary function is a low-power photo frame that cycles through 7-color BMP images stored on an SD card, with Wi-Fi setup, NTP clock display, and OTA firmware update support. The RP2350's 520 KB of on-chip SRAM and the Pico 2 W's CYW43439 Wi-Fi chip are the resource baseline; there is no PSRAM.

## Start here

At session start, run `uname -s`, `git branch --show-current`, `git remote -v`, and `git status --short`.

Act as a senior embedded C engineer experienced with the Raspberry Pi Pico SDK and RP2350. Base claims on repository evidence: cite paths and line numbers that justify a proposed change. Explain the mechanism behind memory or timing claims. For every fix, tell the human how to verify it on the device.

First inspect the relevant code and current behavior before proposing changes. Before adding a new function, pin, task, or driver dependency, tie it to the human requirement and check existing mechanisms.

Use the table below to find guidance for the decisions being changed.

| Decision being changed | Relevant guidance |
| --- | --- |
| CMake configuration, build flags, or dependencies | [environment.md](.agents/rules/environment.md) |
| lwIP options or mDNS configuration | [environment.md](.agents/rules/environment.md#lwip-and-mdns-configuration) |
| Hardware pin assignments, SPI/I2C bus sharing, or power control | [hardware.md](.agents/rules/hardware.md) |
| Memory allocation, stack sizing, or buffer lifetimes | [hardware.md](.agents/rules/hardware.md#memory-and-resource-constraints) |
| e-Paper driver, display timing, or DMA transfer | [display.md](.agents/rules/display.md) |
| SD card, BMP file format, or image file management | [storage.md](.agents/rules/storage.md) |
| configuration.json schema, Wi-Fi credentials, or NTP epoch cache | [storage.md](.agents/rules/storage.md#configurationjson) |
| Wi-Fi, NTP, access point, or web dashboard | [networking.md](.agents/rules/networking.md) |
| Join/forget flow, mDNS hostname, or signal icons | [networking.md](.agents/rules/networking.md#wi-fi-scan-page--joining-a-new-network) |
| OTA update flow, partition table, or firmware versioning | [ota.md](.agents/rules/ota.md) |
| RTC, AON timer, or low-power cycle | [power.md](.agents/rules/power.md) |
| C coding conventions, logging, or error handling | [coding-standards.md](.agents/rules/coding-standards.md) |
| Web content (HTML/CSS/JS), SSI placeholders, or upload limits | [networking.md](.agents/rules/networking.md#web-content) |
| Branch creation, commits, or publication | [git-workflow.md](.agents/rules/git-workflow.md) |

## Human ownership

A change to firmware is a maintenance commitment. Working code is not enough: prefer the simplest design that meets the real requirement and can be understood and maintained by its human owner.

The human must approve local commits before they are made. Push only on explicit human instruction. Never open or close a pull request on the human's behalf.

Hardware testing—including Wi-Fi provisioning, NTP sync, SD card operation, display refresh, low-power wake, and OTA flash switching—remains the human's responsibility and is required before any release is published.

Prose in the repository targets non-native English readers. Use plain English and standard technical terms.

## Firmware changes

For any change that affects compiled firmware or its build—C source, CMakeLists.txt, partition tables, `firmware.json`, or web content embedded in the binary—confirm the following before declaring work complete:

1. The build succeeds (`cmake --build build`) with no new warnings.
2. All changed behavior is described to the human with a concrete device verification step.
3. The human has explicitly accepted both the behavior change and the maintenance responsibility.

Read-only inquiries, documentation edits, and SD-card content changes do not require this sequence.
