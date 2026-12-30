/*****************************************************************************
* | File      	:   DEV_Config.h
* | Author      :   Waveshare team
* | Function    :   Hardware underlying interface
* | Info        :
*                Used to shield the underlying layers of each master
*                and enhance portability
*----------------
* |	This version:   V2.0
* | Date        :   2018-10-30
* | Info        :
* 1.add:
*   UBYTE\UWORD\UDOUBLE
* 2.Change:
*   EPD_RST -> EPD_RST_PIN
*   EPD_DC -> EPD_DC_PIN
*   EPD_CS -> EPD_CS_PIN
*   EPD_BUSY -> EPD_BUSY_PIN
* 3.Remote:
*   EPD_RST_1\EPD_RST_0
*   EPD_DC_1\EPD_DC_0
*   EPD_CS_1\EPD_CS_0
*   EPD_BUSY_1\EPD_BUSY_0
* 3.add:
*   #define DEV_Digital_Write(_pin, _value) bcm2835_GPIOI_write(_pin, _value)
*   #define DEV_Digital_Read(_pin) bcm2835_GPIOI_lev(_pin)
*   #define DEV_SPI_WriteByte(__value) bcm2835_spi_transfer(__value)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documnetation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to  whom the Software is
# furished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS OR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
******************************************************************************/
/**
 * @file DEV_Config.h
 * @brief Hardware abstraction layer for the PhotoPainter RP2350 board.
 *
 * @details
 * Declares pin assignments, type aliases, bus identifiers, and the low-level
 * primitives used by every other driver in this project.  All GPIO numbers
 * are RP2350 GPIO numbers (not physical pin numbers on the header).
 *
 * Bus topology:
 * - @c spi1  — 7.3-inch 7-color e-paper display (EPD), 8 MHz.
 * - @c spi0  — SD card, 12.5 MHz.
 * - @c i2c1  — PCF8563 real-time clock (RTC), 100 kHz, address 0x51.
 * - ADC ch3  — Battery voltage sense (GPIO 29).
 *
 * @note None of these functions are safe to call from an interrupt handler.
 *       The SPI and I2C calls block until the transfer completes, and
 *       @c DEV_Delay_ms() also kicks the watchdog, which must only happen
 *       from the main execution context.
 *
 * @see DEV_Config.c for implementation details.
 */
#ifndef _DEV_CONFIG_H_
#define _DEV_CONFIG_H_

#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "hardware/i2c.h"
#include "hardware/adc.h"
#include "hardware/watchdog.h"
#include "stdio.h"

/** @defgroup type_aliases Portable integer type aliases
 *  @{
 */
#define UBYTE   uint8_t   /**< Unsigned 8-bit integer.  */
#define UWORD   uint16_t  /**< Unsigned 16-bit integer. */
#define UDOUBLE uint32_t  /**< Unsigned 32-bit integer. */
/** @} */

/** @defgroup bus_ids Bus instance identifiers
 *  @{
 */
#define EPD_SPI_PORT    spi1  /**< SPI instance driving the e-paper display. */
#define SD_SPI_PORT     spi0  /**< SPI instance driving the SD card. */
#define RTC_I2C_PORT    i2c1  /**< I2C instance connected to the RTC. */
#define RTC_I2C_Address 0x51  /**< 7-bit I2C address of the PCF8563 RTC. */
/** @} */

/** @defgroup gpio_pins GPIO assignments (RP2350 GPIO numbers)
 *  @{
 */
/* --- e-Paper display (spi1) --- */
#define EPD_RST_PIN     12  /**< EPD hardware reset, active-low.           */
#define EPD_DC_PIN      8   /**< EPD data/command select (high = data).    */
#define EPD_CS_PIN      9   /**< EPD SPI chip-select, active-low.          */
#define EPD_BUSY_PIN    13  /**< EPD busy signal input (high = busy).      */
#define EPD_CLK_PIN     10  /**< EPD SPI clock (spi1 SCK).                 */
#define EPD_MOSI_PIN    11  /**< EPD SPI data out (spi1 TX).               */

/* --- PCF8563 real-time clock (i2c1) --- */
#define RTC_SDA         14  /**< I2C1 SDA.                                 */
#define RTC_SCL         15  /**< I2C1 SCL.                                 */
#define RTC_INT         6   /**< RTC alarm interrupt input, active-low.    */

/* --- Power management --- */
#define EPD_POWER_EN    16  /**< EPD 3.3 V rail enable, active-high.       */
#define CHARGE_STATE    17  /**< Charge-status input (V2 board only).      */
#define BAT_OFF         18  /**< Battery switch; drive low to cut battery. */
#define BAT_STATE       19  /**< Battery-present sense input.              */

/* --- Status LEDs --- */
#define LED_ACT         25  /**< Activity LED, drive high to illuminate.   */
#define LED_PWR         26  /**< Power LED (V2 board only).                */

/* --- SD card (spi0) --- */
#define SD_CS_PIN       5   /**< SD card SPI chip-select, active-low.      */
#define SD_CLK_PIN      2   /**< SD card SPI clock (spi0 SCK).             */
#define SD_MOSI_PIN     3   /**< SD card SPI data out (spi0 TX).           */
#define SD_MISO_PIN     4   /**< SD card SPI data in (spi0 RX).            */

/* --- Miscellaneous --- */
#define VBUS            24  /**< VBUS sense input (high when USB present). */
#define Power_Mode      23  /**< Power-save mode control output.           */
#define VBAT            29  /**< Battery voltage ADC input (ADC channel 3).*/
/** @} */

/*------------------------------------------------------------------------------------------------------*/

/**
 * @brief Drive a GPIO output pin.
 *
 * @param Pin   GPIO number (use one of the @c _PIN constants above).
 * @param Value 0 to drive low, non-zero to drive high.
 *
 * @note The pin must have been configured as an output by @c DEV_GPIO_Mode()
 *       or @c DEV_GPIO_Init() before calling this function.
 */
void DEV_Digital_Write(UWORD Pin, UBYTE Value);

/**
 * @brief Read the current logic level of a GPIO pin.
 *
 * @param Pin GPIO number to read.
 *
 * @return 1 if the pin is high, 0 if low.
 */
UBYTE DEV_Digital_Read(UWORD Pin);

/**
 * @brief Send one byte to the e-paper display over SPI1.
 *
 * @details Wraps @c spi_write_blocking() on @c EPD_SPI_PORT.
 * The caller is responsible for asserting @c EPD_CS_PIN and setting
 * @c EPD_DC_PIN (command vs. data) before calling this function.
 *
 * Example — send command byte 0x04 (Power On):
 * @code
 * DEV_Digital_Write(EPD_DC_PIN, 0);   // command mode
 * DEV_Digital_Write(EPD_CS_PIN, 0);   // select display
 * DEV_SPI_WriteByte(0x04);
 * DEV_Digital_Write(EPD_CS_PIN, 1);   // deselect
 * @endcode
 *
 * @param Value Byte to transmit.
 *
 * @note Blocks until the SPI FIFO has accepted the byte.
 * @warning Not thread-safe; concurrent calls on Core 0 and Core 1 without
 *          external synchronization will corrupt the SPI transfer.
 */
void DEV_SPI_WriteByte(UBYTE Value);

/**
 * @brief Send a buffer of bytes to the e-paper display over SPI1.
 *
 * @details Wraps @c spi_write_blocking() on @c EPD_SPI_PORT.
 * The caller owns @p pData and must keep it valid for the duration of the
 * call.  CS and DC control are the caller's responsibility, the same as
 * for @c DEV_SPI_WriteByte().
 *
 * Example — write 800×480 pixels (one byte per pixel) to the display buffer:
 * @code
 * DEV_Digital_Write(EPD_DC_PIN, 1);   // data mode
 * DEV_Digital_Write(EPD_CS_PIN, 0);   // select display
 * DEV_SPI_Write_nByte(image_buf, 800 * 480);
 * DEV_Digital_Write(EPD_CS_PIN, 1);   // deselect
 * @endcode
 *
 * @param pData Pointer to the byte array to transmit.  Must not be NULL.
 * @param Len   Number of bytes to transmit.
 *
 * @note Blocks until all bytes have been written.
 * @warning The buffer pointed to by @p pData must remain valid (not freed,
 *          not on a stack that unwinds) until the function returns.
 * @warning Not thread-safe for the same reason as @c DEV_SPI_WriteByte().
 */
void DEV_SPI_Write_nByte(UBYTE *pData, UDOUBLE Len);

/**
 * @brief Write one byte to a PCF8563 RTC register over I2C1.
 *
 * @details Transmits a 2-byte I2C write transaction:
 * @code
 * START | 0x51 W | Reg | Value | STOP
 * @endcode
 * The function blocks until the transfer completes or the hardware reports
 * an error (the error code from @c i2c_write_blocking() is discarded).
 *
 * Example — set RTC seconds register (0x02) to 0x00:
 * @code
 * I2C_Write_Byte(0x02, 0x00);  // seconds = 0
 * @endcode
 *
 * @param Reg   Register address within the PCF8563 (0x00–0x12).
 * @param Value Byte to write.
 *
 * @note Not thread-safe.  Callers on Core 0 and Core 1 must serialise access
 *       to @c RTC_I2C_PORT with a mutex.
 */
void I2C_Write_Byte(UBYTE Reg, UBYTE Value);

/**
 * @brief Read one byte from a PCF8563 RTC register over I2C1.
 *
 * @details Performs a combined I2C write-then-read:
 * @code
 * START | 0x51 W | Reg | RESTART | 0x51 R | <Value> | STOP
 * @endcode
 * Both the write and read phases block until the hardware finishes.
 *
 * Example — read the seconds register (0x02):
 * @code
 * UBYTE secs = I2C_Read_Byte(0x02);
 * // secs is BCD-encoded: e.g. 0x45 means 45 seconds.
 * @endcode
 *
 * @param Reg Register address within the PCF8563 (0x00–0x12).
 *
 * @return The byte value read from the register.
 *
 * @note Not thread-safe for the same reason as @c I2C_Write_Byte().
 */
UBYTE I2C_Read_Byte(UBYTE Reg);

/**
 * @brief Block for at least @p xms milliseconds and kick the watchdog.
 *
 * @details Calls @c sleep_ms() followed immediately by @c watchdog_update().
 * The watchdog kick prevents a reset during long display-refresh sequences
 * that intentionally exceed the watchdog period.
 *
 * @param xms Minimum delay in milliseconds.
 *
 * @warning Call only from the main execution context, never from an ISR.
 *          @c watchdog_update() is not safe from interrupt context.
 */
void DEV_Delay_ms(UDOUBLE xms);

/**
 * @brief Initialize all peripherals required by the firmware.
 *
 * @details Performs the following steps in order:
 * 1. @c stdio_init_all() — sets up USB/UART console output.
 * 2. SPI1 at 8 MHz for the e-paper display (CLK = GPIO 10, MOSI = GPIO 11).
 * 3. SPI0 at 12.5 MHz for the SD card (CLK = GPIO 2, MOSI = GPIO 3,
 *    MISO = GPIO 4).
 * 4. I2C1 at 100 kHz for the RTC (SDA = GPIO 14, SCL = GPIO 15).
 * 5. ADC initialisation; selects channel 3 (GPIO 29) for battery sensing.
 * 6. @c DEV_GPIO_Init() — configures all board GPIOs and sets safe defaults.
 *
 * Call this function once at system startup before using any other driver.
 *
 * @return 0 on success.
 *
 * @note Not idempotent.  Calling it a second time re-initialises the
 *       peripherals, which may disturb an in-progress SPI transfer.
 * @note Must be called from Core 0 before Core 1 is launched if Core 1
 *       uses any of the initialised peripherals.
 */
UBYTE DEV_Module_Init(void);

/**
 * @brief Shut down the hardware module (placeholder).
 *
 * @details Currently logs a shutdown message.  No hardware state is altered.
 * Extend this function if a clean peripheral teardown is needed before
 * entering deep sleep or resetting.
 */
void DEV_Module_Exit(void);

#endif
