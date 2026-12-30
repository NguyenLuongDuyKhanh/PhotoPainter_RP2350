/*****************************************************************************
* | File      	:   DEV_Config.c
* | Author      :   Waveshare team
* | Function    :   Hardware underlying interface
* | Info        :
*----------------
* |	This version:   V3.0
* | Date        :   2019-07-31
* | Info        :   
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documnetation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of theex Software, and to permit persons to  whom the Software is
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
 * @file DEV_Config.c
 * @brief Hardware abstraction layer implementation for the PhotoPainter RP2350.
 *
 * @details
 * Implements the GPIO, SPI, I2C, and delay primitives declared in DEV_Config.h.
 * All SPI transfers target the e-paper display on SPI1; the SD card uses a
 * separate SPI0 instance managed by the FatFs_SPI driver.
 *
 * Bus clock rates configured here:
 * - SPI1 (EPD): 8 MHz
 * - SPI0 (SD):  12.5 MHz
 * - I2C1 (RTC): 100 kHz
 *
 * @note None of the functions in this file are safe to call from an interrupt
 *       handler.  SPI and I2C calls block, and DEV_Delay_ms() calls
 *       watchdog_update() which must only run from the main context.
 */
#include "DEV_Config.h"
#include "log.h"


/**
 * @brief Drive a GPIO output pin.
 *
 * Thin wrapper around @c gpio_put().  The pin must already be configured as
 * an output via @c DEV_GPIO_Mode() before calling this function.
 *
 * @param Pin   GPIO number (RP2350 GPIO, not header pin).
 * @param Value 0 to drive low, non-zero to drive high.
 */
void DEV_Digital_Write(UWORD Pin, UBYTE Value)
{
	gpio_put(Pin, Value);
}

/**
 * @brief Read the current logic level of a GPIO pin.
 *
 * Thin wrapper around @c gpio_get().
 *
 * @param Pin GPIO number to sample.
 *
 * @return 1 if the pin is high, 0 if low.
 */
UBYTE DEV_Digital_Read(UWORD Pin)
{
	return gpio_get(Pin);
}

/**
 * @brief Send one byte to the e-paper display over SPI1.
 *
 * @details Passes @p Value to @c spi_write_blocking() on @c EPD_SPI_PORT
 * (SPI1).  The caller must control @c EPD_CS_PIN and @c EPD_DC_PIN before
 * calling this function.
 *
 * Wire-level example — command byte 0x04 (EPD Power On):
 * @code
 * // SPI1 bus: CS asserted, DC = 0 (command)
 * // MOSI: 0x04 -> [0 0 0 0 0 1 0 0]  (MSB first)
 * @endcode
 *
 * @param Value Byte to transmit.
 *
 * @note Blocks until the SPI peripheral accepts the byte into its FIFO.
 * @warning Not thread-safe.  Concurrent access from Core 0 and Core 1
 *          requires an external mutex around CS + transfer sequences.
 */
void DEV_SPI_WriteByte(UBYTE Value)
{
    spi_write_blocking(EPD_SPI_PORT, &Value, 1);
}

/**
 * @brief Send a buffer of bytes to the e-paper display over SPI1.
 *
 * @details Passes @p pData and @p Len directly to @c spi_write_blocking()
 * on @c EPD_SPI_PORT (SPI1).  CS and DC control remain the caller's
 * responsibility.
 *
 * Wire-level example — sending a 3-byte pixel data sequence {0x01, 0x02, 0x03}:
 * @code
 * // SPI1 bus: CS asserted, DC = 1 (data)
 * // MOSI sequence: 0x01, 0x02, 0x03  (each byte MSB first, back-to-back)
 * uint8_t buf[3] = {0x01, 0x02, 0x03};
 * DEV_SPI_Write_nByte(buf, 3);
 * @endcode
 *
 * @param pData Pointer to the byte array to transmit.  Must not be NULL.
 *              The caller owns this buffer and must keep it valid for the
 *              entire duration of the call.
 * @param Len   Number of bytes to transmit.
 *
 * @note Blocks until all bytes have been shifted out.
 * @warning The buffer must not be freed or allowed to go out of scope while
 *          this function is executing.
 * @warning Not thread-safe; see @c DEV_SPI_WriteByte().
 */
void DEV_SPI_Write_nByte(UBYTE *pData, uint32_t Len)
{
    spi_write_blocking(EPD_SPI_PORT, pData, Len);
}

/**
 * @brief Write one byte to a PCF8563 RTC register over I2C1.
 *
 * @details Builds a 2-byte payload @c {Reg, Value} and issues a blocking
 * I2C write transaction on @c RTC_I2C_PORT (I2C1) to the RTC at address
 * @c RTC_I2C_Address (0x51):
 * @code
 * I2C bus:  START | 0xA2 (write) | Reg | Value | STOP
 * @endcode
 *
 * Example — write 0x00 to the seconds register (PCF8563 reg 0x02):
 * @code
 * I2C_Write_Byte(0x02, 0x00);
 * // Bus transaction: START | 0xA2 | 0x02 | 0x00 | STOP
 * @endcode
 *
 * @param Reg   PCF8563 register address (0x00–0x12).
 * @param Value Byte value to write.
 *
 * @note Blocks until the I2C hardware completes the transfer.
 * @note Not thread-safe.  Concurrent callers must serialise access to
 *       @c RTC_I2C_PORT with a mutex.
 * @warning The stack-allocated @c wbuff[2] is only valid for the duration of
 *          the blocking call; this is safe because @c i2c_write_blocking()
 *          copies the data before returning.
 */
void I2C_Write_Byte(UBYTE Reg, UBYTE Value)
{
	UBYTE wbuff[2] = {Reg, Value};
	i2c_write_blocking(RTC_I2C_PORT, RTC_I2C_Address, wbuff, 2, false);
}

/**
 * @brief Read one byte from a PCF8563 RTC register over I2C1.
 *
 * @details Performs a two-phase blocking I2C transaction on @c RTC_I2C_PORT
 * (I2C1):
 * 1. Write phase — sends the register address to set the internal pointer:
 *    @code
 *    I2C bus:  START | 0xA2 (write) | Reg | STOP
 *    @endcode
 * 2. Read phase — reads one byte back:
 *    @code
 *    I2C bus:  START | 0xA3 (read) | <Value> | STOP
 *    @endcode
 *
 * Example — read the minutes register (PCF8563 reg 0x03):
 * @code
 * UBYTE minutes_bcd = I2C_Read_Byte(0x03);
 * // minutes_bcd is BCD-encoded, e.g. 0x25 = 25 minutes.
 * @endcode
 *
 * @param Reg PCF8563 register address (0x00–0x12).
 *
 * @return The byte value read from the register.
 *
 * @note Blocks for both the write and the read phase.
 * @note Not thread-safe; see @c I2C_Write_Byte().
 */
UBYTE I2C_Read_Byte(UBYTE Reg)
{
	UBYTE Value;
	i2c_write_blocking(RTC_I2C_PORT, RTC_I2C_Address, &Reg, 1, false);
	i2c_read_blocking(RTC_I2C_PORT, RTC_I2C_Address, &Value, 1, false);
	return Value;
}

/**
 * @brief Configure a GPIO pin direction.
 *
 * @details Calls @c gpio_init() to clear any previous function assignment,
 * then sets the pin direction with @c gpio_set_dir().
 *
 * @param Pin  GPIO number to configure.
 * @param Mode 0 or @c GPIO_IN for input; any other value for output.
 *
 * @note Does not configure pull-up/pull-down resistors.  Call
 *       @c gpio_pull_up() or @c gpio_pull_down() separately after this
 *       function if a pull is required (see @c DEV_GPIO_Init()).
 */
void DEV_GPIO_Mode(UWORD Pin, UWORD Mode)
{
    gpio_init(Pin);
	if(Mode == 0 || Mode == GPIO_IN) {
		gpio_set_dir(Pin, GPIO_IN);
	} else {
		gpio_set_dir(Pin, GPIO_OUT);
	}
}

/**
 * @brief Block for at least @p xms milliseconds and service the watchdog.
 *
 * @details Calls @c sleep_ms() then @c watchdog_update() so that long
 * e-paper refresh sequences (which call this function many times) do not
 * trigger a watchdog reset.
 *
 * @param xms Minimum delay duration in milliseconds.
 *
 * @warning Call only from the main execution context.  @c watchdog_update()
 *          is not safe from an ISR.
 */
void DEV_Delay_ms(UDOUBLE xms)
{
	sleep_ms(xms);
	watchdog_update();
}

/**
 * @brief Configure all board GPIOs and set their safe power-on defaults.
 *
 * @details Sets the direction and initial output state for every GPIO used
 * by the firmware:
 *
 * | Group        | Pins                                    | Direction |
 * |--------------|-----------------------------------------|-----------|
 * | EPD control  | RST, DC, CS (output); BUSY (input)      | mixed     |
 * | LEDs         | ACT, PWR                                | output    |
 * | SD card      | CS                                      | output    |
 * | RTC          | INT (input, pull-up enabled)            | input     |
 * | Battery      | BAT_OFF (output); BAT_STATE, CHARGE_STATE (input, pull-up) | mixed |
 * | Power        | EPD_POWER_EN (output); VBUS (input)     | mixed     |
 *
 * Default output levels after this call:
 * - Both LEDs off.
 * - EPD_CS_PIN deasserted (high).
 * - BAT_OFF high (battery circuit on).
 * - EPD_POWER_EN high (EPD 3.3 V rail on).
 *
 * @note Called automatically by @c DEV_Module_Init(); do not call it again
 *       unless re-initialisation is explicitly needed.
 */
void DEV_GPIO_Init(void)
{
	// EPD
	DEV_GPIO_Mode(EPD_RST_PIN, 1);
	DEV_GPIO_Mode(EPD_DC_PIN, 1);
	DEV_GPIO_Mode(EPD_CS_PIN, 1);
	DEV_GPIO_Mode(EPD_BUSY_PIN, 0);
	// LED
	DEV_GPIO_Mode(LED_ACT, 1);
	DEV_GPIO_Mode(LED_PWR, 1);
	// SDCARD
	DEV_GPIO_Mode(SD_CS_PIN, 1);
	// RTC
	DEV_GPIO_Mode(RTC_INT, 0);
	gpio_pull_up(RTC_INT);
	// BAT
	DEV_GPIO_Mode(BAT_OFF, 1);
	DEV_GPIO_Mode(BAT_STATE, 0);
	gpio_pull_up(BAT_STATE);
	DEV_GPIO_Mode(CHARGE_STATE, 0);
	gpio_pull_up(CHARGE_STATE);
	// POWER
	DEV_GPIO_Mode(EPD_POWER_EN, 1);
	DEV_GPIO_Mode(VBUS, 0);
	

	DEV_Digital_Write(LED_ACT, 0);	// LED off
	DEV_Digital_Write(LED_PWR, 0);	// LED off
	DEV_Digital_Write(EPD_CS_PIN, 1);
	DEV_Digital_Write(BAT_OFF, 1);	// BAT on
	DEV_Digital_Write(EPD_POWER_EN, 1);	// EPD power on
}

/**
 * @brief Initialize all peripherals required by the firmware.
 *
 * @details Performs full board bring-up in this sequence:
 * 1. @c stdio_init_all() — enables USB/UART console.
 * 2. SPI1 at 8 MHz; assigns GPIO 10 (CLK) and GPIO 11 (MOSI) to SPI
 *    function.
 * 3. SPI0 at 12.5 MHz; assigns GPIO 2 (CLK), GPIO 3 (MOSI), GPIO 4 (MISO)
 *    to SPI function.
 * 4. I2C1 at 100 kHz; assigns GPIO 14 (SDA) and GPIO 15 (SCL) to I2C
 *    function.
 * 5. ADC initialisation; selects channel 3 on GPIO 29 for battery voltage
 *    measurement.
 * 6. @c DEV_GPIO_Init() — configures all board GPIOs with safe defaults.
 *
 * @return 0 on success.
 *
 * @note Call once at system start before using any other driver function.
 *       Calling it a second time re-initialises all peripherals and may
 *       disrupt an ongoing SPI or I2C transfer.
 * @note Must be called from Core 0 before Core 1 is started if Core 1
 *       accesses any of the initialised peripherals.
 */
UBYTE DEV_Module_Init(void)
{
    stdio_init_all();
	
    spi_init(EPD_SPI_PORT, 8000 * 1000);
    gpio_set_function(EPD_CLK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(EPD_MOSI_PIN, GPIO_FUNC_SPI);
	
	spi_init(SD_SPI_PORT, 12500 * 1000);
	gpio_set_function(SD_CLK_PIN, GPIO_FUNC_SPI);
	gpio_set_function(SD_MOSI_PIN, GPIO_FUNC_SPI);
	gpio_set_function(SD_MISO_PIN, GPIO_FUNC_SPI);

	i2c_init(RTC_I2C_PORT, 100 * 1000); 
	gpio_set_function(RTC_SDA, GPIO_FUNC_I2C);
    gpio_set_function(RTC_SCL, GPIO_FUNC_I2C);

	adc_init();
	adc_gpio_init(VBAT);
	adc_select_input(3);

	// GPIO Config
	DEV_GPIO_Init();

    LOG_INFO("DEV_Module_Init OK");
	return 0;
}

/**
 * @brief Shut down the hardware module (placeholder).
 *
 * @details Logs a shutdown message.  No hardware state is altered.
 * Extend this function if a clean peripheral teardown is needed before
 * entering deep sleep or resetting.
 */
void DEV_Module_Exit(void)
{
	LOG_INFO("Module exit");
}
