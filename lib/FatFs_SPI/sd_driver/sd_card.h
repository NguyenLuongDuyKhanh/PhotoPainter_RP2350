/* sd_card.h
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
 * @file sd_card.h
 * @brief Public interface for the SPI-mode SD card block driver.
 *
 * @details
 * Provides initialisation, block-level read/write, card-detect, and sector
 * count functions for SD/SDHC/SDXC cards accessed over SPI.
 *
 * The model is one FatFS volume per SD card; multiple partitions on a single
 * card are not supported.
 *
 * Thread safety:
 * Every public function in this file acquires the mutex embedded in @c sd_card_t
 * (@c pSD->mutex) before touching the bus and releases it on return.  It is
 * therefore safe to call these functions from two different tasks or cores
 * concurrently, subject to the constraint that the underlying @c spi_t mutex
 * is also held around each SPI transaction (handled internally).
 *
 * @see sd_card.c for implementation and wire-level protocol details.
 * @see hw_config.h / hw_config.c to configure the board-specific descriptors.
 */

// Note: The model used here is one FatFS per SD card. 
// Multiple partitions on a card are not supported.

#ifndef _SD_CARD_H_
#define _SD_CARD_H_

#include <stdint.h>
//
#include "hardware/gpio.h"
#include "pico/mutex.h"
//
#include "ff.h"
//
#include "spi.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Descriptor for one physical SD card slot.
 *
 * @details Holds both the static board configuration (SPI bus, GPIO numbers)
 * and the dynamic runtime state (card type, sector count, mount state).
 *
 * Ownership rules:
 * - Objects of this type live in a static array in @c hw_config.c.
 * - Callers receive a pointer via @c sd_get_by_num(); they must never free
 *   that pointer.
 * - The embedded @c mutex serialises all bus access to this card.  Always
 *   hold the mutex (via @c sd_acquire() internally) while reading or writing
 *   the @c m_Status, @c sectors, @c card_type, or @c mounted fields.
 */
typedef struct {
    const char *pcName;      /**< FatFs logical drive name, e.g. @c "0:".  */
    spi_t *spi;              /**< SPI bus instance driving this card.       */
    uint ss_gpio;            /**< Chip-select GPIO number (active-low).     */
    bool use_card_detect;    /**< @c true to use a card-detect GPIO.        */
    uint card_detect_gpio;   /**< Card-detect GPIO; ignored if @c !use_card_detect. */
    uint card_detected_true; /**< Logic level that means "card present";
                                  ignored if @c !use_card_detect.           */
    bool set_drive_strength; /**< @c true to apply @c ss_gpio_drive_strength. */
    enum gpio_drive_strength ss_gpio_drive_strength; /**< Drive strength for CS GPIO. */

    /* Runtime state — protected by @c mutex. */
    int      m_Status;  /**< FatFs disk status bits (@c STA_NOINIT etc.).   */
    uint64_t sectors;   /**< Total sector count; assigned by @c sd_init_card(). */
    int      card_type; /**< Card variant (@c SDCARD_V1 / @c V2 / @c V2HC). */
    mutex_t  mutex;     /**< Serialises all bus operations for this card.   */
    FATFS    fatfs;     /**< FatFs work area; must not be accessed directly. */
    bool     mounted;   /**< @c true after a successful FatFs mount.        */
} sd_card_t;

/** @defgroup sd_errors SD block device error codes
 *  @{
 */
#define SD_BLOCK_DEVICE_ERROR_NONE         0       /**< Success.                                */
#define SD_BLOCK_DEVICE_ERROR_WOULD_BLOCK  -5001   /**< Operation would block.                  */
#define SD_BLOCK_DEVICE_ERROR_UNSUPPORTED  -5002   /**< Unsupported operation or command.       */
#define SD_BLOCK_DEVICE_ERROR_PARAMETER    -5003   /**< Invalid parameter (e.g. out-of-range sector). */
#define SD_BLOCK_DEVICE_ERROR_NO_INIT      -5004   /**< Card not yet initialised.               */
#define SD_BLOCK_DEVICE_ERROR_NO_DEVICE    -5005   /**< Card missing or not responding.         */
#define SD_BLOCK_DEVICE_ERROR_WRITE_PROTECTED -5006 /**< Card or block is write-protected.      */
#define SD_BLOCK_DEVICE_ERROR_UNUSABLE     -5007   /**< Unusable card (voltage or format).      */
#define SD_BLOCK_DEVICE_ERROR_NO_RESPONSE  -5008   /**< No response within the command timeout. */
#define SD_BLOCK_DEVICE_ERROR_CRC          -5009   /**< CRC mismatch on a received block.       */
#define SD_BLOCK_DEVICE_ERROR_ERASE        -5010   /**< Erase error: bad reset or sequence.     */
#define SD_BLOCK_DEVICE_ERROR_WRITE        -5011   /**< SPI write error: data not accepted.     */
/** @} */

/**
 * @brief Initialize the SD card driver (one-time SPI and GPIO setup).
 *
 * @details Configures the card-detect GPIO (if @c use_card_detect is set) and
 * calls @c my_spi_init() for every SPI bus listed in @c hw_config.c.
 * Protected by an internal @c auto_init_mutex so the function is safe to call
 * from both cores simultaneously; only the first call does real work.
 *
 * @return @c true on success, @c false if any SPI bus failed to initialise.
 *
 * @note @c sd_init_card() calls this automatically; you do not normally need
 *       to call it directly.
 */
bool sd_init_driver();

/**
 * @brief Initialise an SD card and prepare it for block transfers.
 *
 * @details Runs the full SPI-mode SD initialisation sequence:
 * 1. Calls @c sd_init_driver() (idempotent).
 * 2. Sends 74+ clock pulses at 400 kHz with CS deasserted to satisfy the
 *    SD power-up requirement.
 * 3. Issues CMD0 (GO_IDLE_STATE) up to 10 times to enter SPI mode.
 * 4. Issues CMD8 (SEND_IF_COND) to distinguish v1.x from v2.x cards.
 * 5. Optionally enables CRC with CMD59 (compile-time @c SD_CRC_ENABLED).
 * 6. Reads OCR (CMD58) to verify 3.3 V support.
 * 7. Repeats ACMD41 until the card leaves idle state.
 * 8. For v2 cards, reads OCR again to detect SDHC/SDXC (CCS bit).
 * 9. Issues CMD9 (SEND_CSD) to determine sector count.
 * 10. Issues CMD16 to fix the block size at 512 bytes.
 * 11. Switches SPI clock to the full data rate from the @c spi_t descriptor.
 *
 * @param pSD Pointer to the card descriptor.  Must not be @c NULL.
 *
 * @return @c pSD->m_Status on completion.
 *         - 0 means success (card is ready).
 *         - @c STA_NOINIT bit set means initialisation failed.
 *         - @c STA_NODISK bit set means no card was detected.
 *
 * @note Acquires @c pSD->mutex for the entire initialisation sequence.
 * @note Must complete all SD writes before calling this function; the mutex
 *       is not re-entrant.
 */
int sd_init_card(sd_card_t *pSD);

/**
 * @brief Write contiguous 512-byte blocks to the SD card.
 *
 * @details Acquires @c pSD->mutex and @c pSD->spi->mutex, then issues either
 * a single-block or multi-block write command depending on @p blockCnt:
 *
 * Single block (@p blockCnt == 1) — CMD24 sequence:
 * @code
 * CMD24 | addr(32-bit) | CRC7
 * 0xFE  | data[512]    | CRC16   <- start-block token + data + checksum
 * @endcode
 *
 * Multiple blocks (@p blockCnt > 1) — CMD25 sequence:
 * @code
 * ACMD23 | blockCnt    <- pre-erase hint (optional, improves speed)
 * CMD25  | addr(32-bit)
 * 0xFC   | data[512]   | CRC16   <- repeated for each block
 * 0xFD                           <- stop-transmission token
 * CMD13                          <- verify final status
 * @endcode
 *
 * Address encoding:
 * - SDSC (CCS=0): @p ulSectorNumber × 512 (byte address).
 * - SDHC/SDXC (CCS=1): @p ulSectorNumber directly (block address).
 *
 * @param pSD            Pointer to the initialised card descriptor.
 * @param buffer         Pointer to the source data.  Must point to at least
 *                       @p blockCnt × 512 bytes.  The caller owns this buffer
 *                       and must keep it valid until the function returns.
 * @param ulSectorNumber Logical block address (LBA) of the first sector to
 *                       write.
 * @param blockCnt       Number of 512-byte sectors to write.  Must be ≥ 1.
 *
 * @return @c SD_BLOCK_DEVICE_ERROR_NONE (0) on success, or a negative
 *         @c SD_BLOCK_DEVICE_ERROR_* code on failure.
 *
 * @note Thread-safe; the internal mutex serialises concurrent callers.
 * @warning Do not call from an ISR — this function blocks until all data is
 *          transferred and the card signals ready.
 * @warning Ensure all writes complete before calling @c powerOff() or
 *          removing power; partial writes will corrupt the filesystem.
 */
int sd_write_blocks(sd_card_t *pSD, const uint8_t *buffer,
                    uint64_t ulSectorNumber, uint32_t blockCnt);

/**
 * @brief Read contiguous 512-byte blocks from the SD card.
 *
 * @details Acquires @c pSD->mutex and @c pSD->spi->mutex, then issues either
 * a single-block or multi-block read command:
 *
 * Single block (@p ulSectorCount == 1) — CMD17 sequence:
 * @code
 * CMD17 | addr(32-bit) | CRC7
 * 0xFE  | data[512]    | CRC16   <- start-block token + data + checksum
 * @endcode
 *
 * Multiple blocks (@p ulSectorCount > 1) — CMD18 sequence:
 * @code
 * CMD18 | addr(32-bit)
 * 0xFE  | data[512]    | CRC16   <- repeated for each block
 * CMD12                          <- stop-transmission
 * @endcode
 *
 * @param pSD            Pointer to the initialised card descriptor.
 * @param buffer         Destination buffer.  Must be large enough for
 *                       @p ulSectorCount × 512 bytes.  The caller owns this
 *                       buffer; it must remain valid until the function
 *                       returns.
 * @param ulSectorNumber Logical block address (LBA) of the first sector to
 *                       read.
 * @param ulSectorCount  Number of 512-byte sectors to read.  Must be ≥ 1.
 *
 * @return @c SD_BLOCK_DEVICE_ERROR_NONE (0) on success, or a negative
 *         @c SD_BLOCK_DEVICE_ERROR_* code on failure.
 *
 * @note Thread-safe; the internal mutex serialises concurrent callers.
 * @warning Do not call from an ISR — this function blocks until all data is
 *          received.
 */
int sd_read_blocks(sd_card_t *pSD, uint8_t *buffer, uint64_t ulSectorNumber,
                   uint32_t ulSectorCount);

/**
 * @brief Check whether an SD card is physically present.
 *
 * @details If @c pSD->use_card_detect is @c false (the case on this board),
 * the function clears @c STA_NODISK unconditionally and returns @c true.
 * If @c use_card_detect is @c true it reads @c card_detect_gpio and compares
 * the level to @c card_detected_true.
 *
 * Updates @c pSD->m_Status side-effect:
 * - Card present: clears @c STA_NODISK.
 * - Card absent:  sets @c STA_NODISK | @c STA_NOINIT and sets
 *   @c card_type = @c SDCARD_NONE.
 *
 * @param pSD Pointer to the card descriptor.
 *
 * @return @c true if a card is present (or detection is disabled),
 *         @c false if the slot is empty.
 */
bool sd_card_detect(sd_card_t *pSD);

/**
 * @brief Return the total sector count of the SD card.
 *
 * @details Issues CMD9 (SEND_CSD) and parses the returned CSD register to
 * calculate the number of 512-byte sectors.  The card must already be
 * initialised with @c sd_init_card().
 *
 * @param pSD Pointer to the initialised card descriptor.
 *
 * @return Total number of 512-byte sectors, or 0 if the CSD could not be
 *         read.
 *
 * @note Acquires @c pSD->mutex internally.
 */
uint64_t sd_sectors(sd_card_t *pSD);

#ifdef __cplusplus
}
#endif

#endif
/* [] END OF FILE */
