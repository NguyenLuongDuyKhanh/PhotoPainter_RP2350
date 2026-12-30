/* sd_spi.h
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
 * @file sd_spi.h
 * @brief SD card SPI transaction layer — CS control and bus access wrappers.
 *
 * @details
 * Sits between the SD command layer (sd_card.c) and the DMA SPI driver
 * (spi.c).  Every public function here operates on a single SD card
 * identified by its sd_card_t descriptor.
 *
 * Bus access protocol enforced by this layer:
 * 1. Call sd_spi_acquire() — locks the SPI mutex and asserts CS.
 * 2. Call sd_spi_write() / sd_spi_transfer() as needed.
 * 3. Call sd_spi_release() — deasserts CS and releases the mutex.
 *
 * CS is active-low.  A one-byte fill (0xFF) is clocked out immediately after
 * CS assertion and again after CS deassertion so the SD card can synchronise
 * its DO output (required by the SD SPI specification).
 *
 * @note None of the functions here are safe to call from an ISR.
 * @see sd_card.h for the high-level block read/write API.
 * @see spi.h for the underlying DMA transfer layer.
 */

#ifndef _SD_SPI_H_
#define _SD_SPI_H_

#include <stdint.h>
#include "sd_card.h"

/**
 * @brief Set the SPI clock to the full data-transfer rate.
 *
 * @details Sets pSD->spi->hw_inst baud rate to pSD->spi->baud_rate
 * (12.5 MHz for this board).  Called by sd_init_card() after the
 * initialisation sequence completes.
 *
 * @param pSD Pointer to the initialised SD card descriptor.
 *
 * @note The actual hardware frequency is the highest achievable rate that
 *       does not exceed baud_rate; the driver logs the actual value.
 */
void sd_spi_go_high_frequency(sd_card_t *pSD);

/**
 * @brief Set the SPI clock to the low initialisation rate (~400 kHz).
 *
 * @details The SD SPI specification requires a clock of 100-400 kHz during
 * card power-up and the CMD0/CMD8 exchange.  After sd_init_card2() succeeds,
 * the driver switches to the full rate with sd_spi_go_high_frequency().
 *
 * @param pSD Pointer to the SD card descriptor.
 */
void sd_spi_go_low_frequency(sd_card_t *pSD);

/**
 * @brief Transfer bytes in both directions simultaneously over SPI.
 *
 * @details Delegates to spi_transfer().  Either tx or rx may be NULL:
 * - tx == NULL: SPI_FILL_CHAR (0xFF) is sent for every byte.
 * - rx == NULL: received bytes are discarded.
 *
 * Example — read 512 bytes into a buffer without sending real data:
 * @code
 * uint8_t buf[512];
 * sd_spi_transfer(pSD, NULL, buf, 512);
 * @endcode
 *
 * @param pSD    Pointer to the SD card descriptor (determines which SPI bus).
 * @param tx     Source buffer, or NULL.  Must remain valid for the call's
 *               duration.
 * @param rx     Destination buffer, or NULL.  Must remain valid for the
 *               call's duration.
 * @param length Number of bytes to transfer.
 *
 * @return true on success, false on DMA timeout.
 *
 * @note The caller must have acquired the bus with sd_spi_acquire() before
 *       calling this function.
 */
bool sd_spi_transfer(sd_card_t *pSD, const uint8_t *tx, uint8_t *rx, size_t length);

/**
 * @brief Send one byte and return the byte received simultaneously.
 *
 * @details Performs a 1-byte full-duplex transfer via spi_transfer().
 * This is the primitive used to send SD commands and to clock out fill bytes
 * while reading responses.
 *
 * Example — send a fill byte and read the card's R1 response:
 * @code
 * uint8_t r1 = sd_spi_write(pSD, 0xFF);
 * // 0xFF = no data, just clock; r1 == 0x00 when card is ready
 * @endcode
 *
 * @param pSD   Pointer to the SD card descriptor.
 * @param value Byte to transmit.
 *
 * @return Byte received from the SD card during the same clock cycle.
 *
 * @note The caller must hold the bus (via sd_spi_acquire()).
 */
uint8_t sd_spi_write(sd_card_t *pSD, const uint8_t value);

/**
 * @brief Briefly deassert then reassert CS to satisfy cards that require a
 *        CS pulse between transactions.
 *
 * @details Some SD cards require CS to go high briefly between consecutive bus
 * transactions.  This function calls sd_spi_deselect() (CS high + 1 fill
 * byte) then sd_spi_select() (CS low + 1 fill byte) with a minimum CS-high
 * pulse of 200 ns (tCSH).
 *
 * @param pSD Pointer to the SD card descriptor.
 *
 * @note Called from the multi-block write sequence in sd_card.c between
 *       the ACMD23 application command and the CMD25 write command.
 */
void sd_spi_deselect_pulse(sd_card_t *pSD);

/**
 * @brief Acquire the SPI bus and assert CS for this SD card.
 *
 * @details Locks pSD->spi->mutex (via spi_lock()), drives CS low, and
 * clocks out one fill byte (0xFF) to let the card synchronise.
 *
 * Always pair with sd_spi_release().
 *
 * @param pSD Pointer to the SD card descriptor.
 *
 * @note Blocks until the mutex is available.
 * @warning Do not call from an ISR.
 */
void sd_spi_acquire(sd_card_t *pSD);

/**
 * @brief Deassert CS and release the SPI bus.
 *
 * @details Drives CS high, clocks out one fill byte so the card releases its
 * MISO line (required for correct bus sharing), then calls spi_unlock().
 *
 * @param pSD Pointer to the SD card descriptor.
 *
 * @note Must be called only by the context that called sd_spi_acquire().
 */
void sd_spi_release(sd_card_t *pSD);

/**
 * @brief Send the SD card power-up initialising sequence on the SPI bus.
 *
 * @details Satisfies the SD SPI specification requirement for at least 74
 * clock pulses with DI (MOSI) and CS both held high before sending CMD0.
 * The function sends 0xFF bytes for at least 1 ms, which exceeds the
 * 74-clock / supply-ramp-up minimum.
 *
 * Wire-level effect (CS high throughout):
 * @code
 * CS:   ____________  (held high)
 * MOSI: 0xFF 0xFF 0xFF ... (repeated for >= 1 ms)
 * @endcode
 *
 * @param pSD Pointer to the SD card descriptor.
 *
 * @note Called once during sd_init_card2(), before CMD0.
 * @note The CS GPIO is restored to its state before the call.
 */
void sd_spi_send_initializing_sequence(sd_card_t *pSD);

#endif

/* [] END OF FILE */
