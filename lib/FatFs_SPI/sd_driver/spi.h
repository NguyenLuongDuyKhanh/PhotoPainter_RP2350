/* spi.h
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
 * @file spi.h
 * @brief DMA-driven SPI bus driver for the SD card interface.
 *
 * @details
 * Declares the @c spi_t descriptor struct and the low-level SPI primitives
 * used by the SD card layer.  Transfers are performed with two DMA channels
 * (one TX, one RX) so the CPU is free while data moves between memory and the
 * SPI FIFO.  An interrupt on RX-DMA completion signals the end of each
 * transfer via a semaphore.
 *
 * Thread safety:
 * @c spi_transfer(), @c spi_lock(), and @c spi_unlock() are the only
 * functions called from application context.  @c spi_irq_handler() runs in
 * interrupt context and must not block.  The @c mutex embedded in @c spi_t
 * serialises concurrent callers; never call @c spi_transfer() without
 * holding that mutex (the SD card layer does this via @c sd_spi_acquire() /
 * @c sd_spi_release()).
 *
 * @note The SPI instance initialised here (SPI0) is shared exclusively by the
 *       SD card in this project.  The EPD uses a separate SPI1 managed in
 *       DEV_Config.c without DMA.
 */

#pragma once

#include <stdbool.h>
//
// Pico includes
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/spi.h"
#include "pico/mutex.h"
#include "pico/sem.h"
#include "pico/types.h"

/** Byte transmitted when the host has no real data to send (keeps SCLK running
 *  so the SD card can respond). */
#define SPI_FILL_CHAR (0xFF)

/**
 * @brief Descriptor for one hardware SPI peripheral used for SD card access.
 *
 * @details Holds the static board configuration (GPIO numbers, baud rate) and
 * the runtime DMA state.  Objects of this type live in the static @c spis[]
 * array in @c hw_config.c; callers must never free the pointer received from
 * @c spi_get_by_num().
 *
 * Concurrency:
 * - @c mutex serialises access to the SPI bus when multiple SD cards share
 *   one instance (or when the driver is called from two cores).
 * - @c sem is a binary semaphore released by @c spi_irq_handler() on RX-DMA
 *   completion.  @c spi_transfer() blocks on this semaphore.
 */
typedef struct {
    /* Board configuration — set once in hw_config.c. */
    spi_inst_t *hw_inst;  /**< Pico SDK SPI instance (@c spi0 or @c spi1). */
    uint miso_gpio;        /**< MISO GPIO number.                            */
    uint mosi_gpio;        /**< MOSI GPIO number.                            */
    uint sck_gpio;         /**< SCK GPIO number.                             */
    uint baud_rate;        /**< Requested SPI clock rate in Hz.              */

    bool set_drive_strength;  /**< @c true to apply the drive-strength fields below. */
    enum gpio_drive_strength mosi_gpio_drive_strength; /**< Drive strength for MOSI. */
    enum gpio_drive_strength sck_gpio_drive_strength;  /**< Drive strength for SCK.  */

    /* Runtime state — initialised by my_spi_init(). */
    uint tx_dma;                   /**< TX DMA channel number.               */
    uint rx_dma;                   /**< RX DMA channel number.               */
    dma_channel_config tx_dma_cfg; /**< TX DMA channel configuration.        */
    dma_channel_config rx_dma_cfg; /**< RX DMA channel configuration.        */
    irq_handler_t dma_isr;        /**< DMA completion ISR; set in hw_config.c. */
    bool initialized;              /**< @c true after @c my_spi_init() completes. */
    semaphore_t sem;               /**< Released by ISR on RX-DMA completion. */
    mutex_t mutex;                 /**< Serialises concurrent bus access.    */
} spi_t;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief DMA completion interrupt handler for the SPI bus.
 *
 * @details Checks whether the RX DMA channel belonging to @p pSPI has raised
 * an interrupt on DMA_IRQ_0 (or DMA_IRQ_1 if configured with
 * @c set_spi_dma_irq_channel(true, ...)), clears the interrupt flag, and
 * releases @c pSPI->sem to unblock @c spi_transfer().
 *
 * @param pSPI Pointer to the SPI descriptor whose DMA channel fired.
 *
 * @note Runs in interrupt context.  Must not call any blocking functions.
 * @note Marked @c __not_in_flash_func so it executes from SRAM, avoiding
 *       XIP flash latency during the interrupt.
 */
void __not_in_flash_func(spi_irq_handler)(spi_t *pSPI);

/**
 * @brief Perform a full-duplex DMA SPI transfer.
 *
 * @details Configures and starts the TX and RX DMA channels simultaneously,
 * then waits on @c pSPI->sem (released by @c spi_irq_handler()) for up to
 * 1 second.
 *
 * Buffer rules:
 * - If @p tx is @c NULL, @c SPI_FILL_CHAR (0xFF) is repeated for every byte
 *   transmitted (DMA read address is not incremented).
 * - If @p rx is @c NULL, received bytes are discarded into a static dummy
 *   variable (DMA write address is not incremented).
 * - At least one of @p tx or @p rx must be non-NULL.
 *
 * Example — write 512 bytes from a buffer and discard the response:
 * @code
 * spi_transfer(pSPI, write_buf, NULL, 512);
 * @endcode
 *
 * Example — read 512 bytes while clocking out fill bytes:
 * @code
 * spi_transfer(pSPI, NULL, read_buf, 512);
 * @endcode
 *
 * @param pSPI   Pointer to an initialised @c spi_t descriptor.
 * @param tx     Source buffer, or @c NULL to send @c SPI_FILL_CHAR.
 *               Must remain valid until the function returns.
 * @param rx     Destination buffer, or @c NULL to discard received bytes.
 *               Must remain valid until the function returns.
 * @param length Number of bytes to transfer.
 *
 * @return @c true on success, @c false if the DMA completion semaphore timed
 *         out (1-second timeout).
 *
 * @note The caller must hold @c pSPI->mutex before calling this function.
 *       The SD card layer handles this via @c sd_spi_acquire().
 * @note Marked @c __not_in_flash_func to keep the DMA kick path in SRAM.
 * @warning Not safe to call from an ISR.
 */
bool __not_in_flash_func(spi_transfer)(spi_t *pSPI, const uint8_t *tx, uint8_t *rx, size_t length);

/**
 * @brief Acquire exclusive access to the SPI bus.
 *
 * @details Calls @c mutex_enter_blocking() on @c pSPI->mutex.  Blocks until
 * no other caller holds the mutex.
 *
 * @param pSPI Pointer to an initialised @c spi_t descriptor.
 *
 * @note Always pair with @c spi_unlock().
 * @warning Calling from two contexts on the same @p pSPI without pairing
 *          unlock will deadlock.
 */
void spi_lock(spi_t *pSPI);

/**
 * @brief Release exclusive access to the SPI bus.
 *
 * @param pSPI Pointer to an initialised @c spi_t descriptor.
 *
 * @note Must be called only by the context that called @c spi_lock().
 */
void spi_unlock(spi_t *pSPI);

/**
 * @brief Initialise the SPI peripheral and its DMA channels.
 *
 * @details Idempotent: the first call does the real work and sets
 * @c pSPI->initialized; subsequent calls return @c true immediately.
 *
 * Steps performed on first call:
 * 1. Initialises @c pSPI->mutex and @c pSPI->sem.
 * 2. Calls @c spi_init() at 100 kHz and sets 8-bit, CPOL=0, CPHA=0, MSB-first.
 * 3. Assigns MISO, MOSI, SCK to @c GPIO_FUNC_SPI.
 * 4. Optionally sets drive strength on MOSI and SCK.
 * 5. Enables the MISO pull-up (required by SD card specification).
 * 6. Claims two unused DMA channels (TX and RX) and configures them for
 *    8-bit transfers paced by the SPI FIFO DREQ signals.
 * 7. Registers @c pSPI->dma_isr as the DMA completion interrupt handler and
 *    enables DMA_IRQ_0 (or DMA_IRQ_1 based on @c set_spi_dma_irq_channel()).
 *
 * @param pSPI Pointer to the @c spi_t descriptor to initialise.
 *
 * @return @c true on success, @c false if DMA channel claim fails.
 *
 * @note @c sd_init_driver() calls this; you do not normally call it directly.
 * @note Not thread-safe across multiple simultaneous first-callers; protect
 *       the call site with a mutex if needed (the SD driver uses
 *       @c auto_init_mutex for this).
 */
bool my_spi_init(spi_t *pSPI);

/**
 * @brief Select which DMA IRQ channel the driver uses and whether it is shared.
 *
 * @details Must be called before @c my_spi_init() if you want non-default
 * IRQ routing.  Defaults are @c useChannel1 = @c false (DMA_IRQ_0) and
 * @c shared = @c true.
 *
 * @param useChannel1 @c true to use @c DMA_IRQ_1; @c false for @c DMA_IRQ_0.
 * @param shared      @c true to add a shared handler (allows other drivers to
 *                    share the same IRQ); @c false for an exclusive handler.
 *
 * @note Changing this after @c my_spi_init() has run has no effect.
 */
void set_spi_dma_irq_channel(bool useChannel1, bool shared);

#ifdef __cplusplus
}
#endif

#ifndef NO_PICO_LED
#  define USE_LED 1
#endif

#if USE_LED
#  define LED_PIN 25
#  define LED_INIT()                     \
    {                                    \
        gpio_init(LED_PIN);              \
        gpio_set_dir(LED_PIN, GPIO_OUT); \
    }
#  define LED_ON() gpio_put(LED_PIN, 1)
#  define LED_OFF() gpio_put(LED_PIN, 0)
#else
#  define LED_ON()
#  define LED_OFF()
#  define LED_INIT()
#endif

/* [] END OF FILE */
