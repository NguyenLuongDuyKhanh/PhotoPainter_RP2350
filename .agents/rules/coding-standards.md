## Coding Standards

### Language and standard

All firmware source is C (C11 or the Pico SDK default; `main.c` and most library files are `.c`). The configuration module (`lib/Configuration/configuration_manager.cpp`) uses C++17. Do not introduce C++ dependencies into C translation units. Compile with no exceptions (`JSON_NOEXCEPTION` is set for the C++ file in `CMakeLists.txt`).

The C++ module exposes a pure-C API through `lib/Configuration/configuration_manager.h` using `extern "C"` linkage. All functions in that header can be called from `.c` files without any C++ knowledge.

### Naming conventions

- Functions: `snake_case`
- Constants and macros: `UPPER_SNAKE_CASE`
- Types defined with `typedef struct`: `TypeName_t` or `TypeName` (match surrounding code)
- File names: match the module they define (e.g. `DEV_Config.h` for `DEV_Config.c`)

Match the naming style of the file being changed rather than inventing a new convention.

### Header guards

Use `#ifndef _MODULE_H_ / #define _MODULE_H_ / ... / #endif` (existing style). `#pragma once` is acceptable in new files if the toolchain supports it, but do not convert existing guards.

### Logging

Use the macros from `lib/Logger/log.h`:

```c
LOG_ERROR("message: %d", value);   // Always logged (level 1+)
LOG_INFO("message: %s", str);      // Logged at INFO and DEBUG (level 2+)
LOG_DEBUG("message: 0x%x", val);   // Logged only at DEBUG (level 3)
```

Do not use raw `printf` for application logging. `printf` is routed to UART only; `log_write` sends to both UART and the SD log file. Use `LOG_DEBUG` for measurements and diagnostics, `LOG_INFO` for normal flow milestones, and `LOG_ERROR` before any error return or fallback.

Log messages include file, line, and function automatically via the macros. Do not duplicate this information in the message text.

### Error handling

Log with `LOG_ERROR` before every error return. No C++ exceptions. No `abort()` except in the documented low-power entry failure path. Return error codes from functions that can fail; check and log them at the call site.

### Memory safety

No dynamic heap allocation in normal firmware operation. The main display loop, BMP reader, and display driver all use static or stack buffers. If a new feature requires a heap allocation, justify the size, check the return value, and log the failure before returning.

The BMP reader processes one pixel row at a time; do not load an entire BMP into RAM. The DMA transfer reads from a single pre-built frame buffer; do not add a second full-frame buffer.

For C++ code (`configuration_manager.cpp`): use `JSON_NOEXCEPTION` (already set in `CMakeLists.txt`). Check for json parse errors with the `is_discarded()` method rather than try/catch. Use `std::vector` and `std::string` only for short-lived in-memory state whose size is bounded by the 64 KiB `configuration.json` read limit.

### Comment style

Comment only non-obvious constraints, ownership, or necessary contracts. Comments must describe what is currently true about the code, not what it used to be or what was considered during development. Keep comments short. Remove narration and investigation history before submitting changes.

### Integer types

Use `UBYTE` (`uint8_t`), `UWORD` (`uint16_t`), and `UDOUBLE` (`uint32_t`) from `DEV_Config.h` when matching the existing driver code. Use `uint8_t`, `uint16_t`, `uint32_t` from `<stdint.h>` in new utility code.

### No raw SPI/I2C access

Access the e-paper exclusively through `lib/e-Paper/EPD_7in3f.c` and `lib/Config/DEV_Config.c`. Access the SD card exclusively through the FatFs API. Access the RTC exclusively through `lib/RTC/waveshare_PCF85063.c` and `lib/RTC/aon_rtc_time.c`. Do not write directly to SPI or I2C hardware registers.
