/* hw_config.c
Copyright 2021 Carl John Kugler III

Licensed under the Apache License, Version 2.0 (the License); you may not use 
this file except in compliance with the License. You may obtain a copy of the 
License at

   http://www.apache.org/licenses/LICENSE-2.0 
Unless required by applicable law or agreed to in writing, software distributed 
under the License is distributed on an AS IS BASIS, WITHOUT WARRANTIES OR 
CONDITIONS OF ANY KIND, either express or implied. See the License for the 
specific language governing permissions and limitations under the License.
*/
/**
 * @file hw_config.c
 * @brief Board-specific hardware configuration for SPI and SD card instances.
 *
 * @details
 * Defines the concrete @c spi_t and @c sd_card_t descriptor objects that the
 * FatFs_SPI driver uses at runtime.  Tailor the values in @c spis[] and
 * @c sd_cards[] to match the physical wiring of this board.
 *
 * This project has one SPI bus (SPI0) shared exclusively by one SD card:
 * - MISO: GPIO 4  (SD_MISO_PIN)
 * - MOSI: GPIO 3  (SD_MOSI_PIN)
 * - SCK:  GPIO 2  (SD_CLK_PIN)
 * - CS:   GPIO 5  (SD_CS_PIN)
 * - Clock rate: 12.5 MHz (actual rate limited by SPI slew rate)
 *
 * The SD card is mounted as FatFs logical drive @c "0:".
 *
 * @note The CS GPIO for this board is driven directly by firmware rather than
 *       by the SPI PL022 hardware, so the GPIO is not set to @c GPIO_FUNC_SPI.
 *
 * @see sd_card.h, spi.h for the descriptor struct definitions.
 * @see DEV_Config.h for the GPIO number macros used here.
 */

#include <string.h>
//
#include "my_debug.h"
//
#include "hw_config.h"
//
#include "ff.h" /* Obtains integer types */
//
#include "diskio.h" /* Declarations of disk functions */

#include "DEV_Config.h"

void spi_dma_isr();

/**
 * @brief SPI bus descriptor table.
 *
 * @details One entry per hardware SPI peripheral used for SD cards.
 * Multiple SD cards can share one SPI instance provided they use different
 * chip-select lines; in that case add additional @c sd_card_t entries that
 * point to the same @c spi_t.
 *
 * Fields set here:
 * - @c hw_inst      — Pico SDK SPI instance (@c spi0 / @c spi1).
 * - @c miso_gpio    — GPIO number for MISO.
 * - @c mosi_gpio    — GPIO number for MOSI (also reused below for drive
 *                     strength; this is a known field alias in this config).
 * - @c sck_gpio     — GPIO number for SCK.
 * - @c baud_rate    — Requested clock rate in Hz; the actual rate is the
 *                     nearest achievable value below this.
 * - @c dma_isr      — DMA completion ISR installed by @c my_spi_init().
 *
 * @note Drive-strength fields (@c mosi_gpio / @c sck_gpio assigned
 *       @c GPIO_DRIVE_STRENGTH_2MA) shadow the GPIO number fields.  This is
 *       intentional: the struct uses the same field for both purposes
 *       depending on @c set_drive_strength.
 */
static spi_t spis[] = {  // One for each SPI.
    {
        .hw_inst = SD_SPI_PORT,  // SPI component
        .miso_gpio = SD_MISO_PIN,  // GPIO number (not pin number)
        .mosi_gpio = SD_MOSI_PIN,
        .sck_gpio = SD_CLK_PIN,
        .mosi_gpio = GPIO_DRIVE_STRENGTH_2MA,
        .sck_gpio = GPIO_DRIVE_STRENGTH_2MA,

        /* The choice of SD card matters! SanDisk runs at the highest speed. PNY
           can only mangage 5 MHz. Those are all I've tried. */
        //.baud_rate = 1000 * 1000,
        .baud_rate = 12500 * 1000,  // The limitation here is SPI slew rate.
        //.baud_rate = 25 * 1000 * 1000, // Actual frequency: 20833333. Has
        // worked for me with SanDisk.

        .dma_isr = spi_dma_isr
    }
};

/**
 * @brief SD card descriptor table.
 *
 * @details One entry per physical SD card slot wired to this board.
 * Fields set here:
 * - @c pcName    — FatFs logical drive identifier (e.g. @c "0:").
 * - @c spi       — Pointer to the @c spi_t entry that drives this card.
 * - @c ss_gpio   — Chip-select GPIO number for this card (also reused for
 *                  drive strength; same alias pattern as @c spi_t above).
 * - @c m_Status  — Initial status; @c STA_NOINIT until @c sd_init_card()
 *                  succeeds.
 *
 * @note @c use_card_detect is not set (defaults to @c false), so the driver
 *       assumes the card is always present.  Card absence is detected
 *       implicitly when commands time out during @c sd_init_card().
 */
static sd_card_t sd_cards[] = {  // One for each SD card
    {
        .pcName = "0:",           // Name used to mount device
        .spi = &spis[0],          // Pointer to the SPI driving this card
        .ss_gpio = SD_CS_PIN,             // The SPI slave select GPIO for this SD card
        //.use_card_detect = false,
        .ss_gpio = GPIO_DRIVE_STRENGTH_2MA,
        .m_Status = STA_NOINIT
    }
};

/**
 * @brief DMA completion ISR for the SD card SPI bus.
 *
 * @details Delegates to @c spi_irq_handler() for the first (and only) entry
 * in @c spis[].  Registered as the DMA IRQ handler in @c my_spi_init() via
 * the @c dma_isr field of the @c spi_t descriptor.
 *
 * @note Runs in interrupt context.  Must complete quickly and must not call
 *       any blocking SDK functions.
 */
void spi_dma_isr() { spi_irq_handler(&spis[0]); }

/* ********************************************************************** */

/**
 * @brief Return the number of configured SD card slots.
 *
 * @return Number of entries in the @c sd_cards[] table (always 1 for this
 *         board).
 */
size_t sd_get_num() { return count_of(sd_cards); }

/**
 * @brief Look up an SD card descriptor by index.
 *
 * @param num Zero-based index into the @c sd_cards[] table.
 *
 * @return Pointer to the @c sd_card_t descriptor, or @c NULL if @p num is
 *         out of range.
 *
 * @note The returned pointer is into a static array; the caller must not free
 *       it.  The descriptor is shared state — concurrent modification from
 *       multiple cores requires the mutex embedded in @c sd_card_t.
 */
sd_card_t *sd_get_by_num(size_t num) {
    if (num <= sd_get_num()) {
        return &sd_cards[num];
    } else {
        return NULL;
    }
}

/**
 * @brief Return the number of configured SPI bus instances.
 *
 * @return Number of entries in the @c spis[] table (always 1 for this board).
 */
size_t spi_get_num() { return count_of(spis); }

/**
 * @brief Look up an SPI bus descriptor by index.
 *
 * @param num Zero-based index into the @c spis[] table.
 *
 * @return Pointer to the @c spi_t descriptor, or @c NULL if @p num is out of
 *         range.
 *
 * @note The returned pointer is into a static array; the caller must not free
 *       it.
 */
spi_t *spi_get_by_num(size_t num) {
    if (num <= sd_get_num()) {
        return &spis[num];
    } else {
        return NULL;
    }
}

/* [] END OF FILE */
