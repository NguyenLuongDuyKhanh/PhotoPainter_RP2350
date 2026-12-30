/* hw_config.h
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
 * @file hw_config.h
 * @brief Hardware configuration accessors for SPI and SD card descriptors.
 *
 * @details
 * Declares the accessor functions that the FatFs_SPI driver uses to retrieve
 * the board-specific spi_t and sd_card_t descriptor objects defined in
 * hw_config.c.
 *
 * The design keeps board configuration in one translation unit (hw_config.c)
 * and exposes it only through these functions.  To support a different board
 * or add more SD card slots, modify hw_config.c without touching this header
 * or the driver internals.
 *
 * @see hw_config.c (in lib/Config/) for the concrete descriptors.
 * @see sd_card.h and spi.h for the descriptor struct definitions.
 */

#pragma once

#include "ff.h"
#include "sd_card.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Return the number of configured SD card slots.
 *
 * @return Count of sd_card_t entries in the hw_config.c table.
 *         Always 1 for this board.
 */
size_t sd_get_num();

/**
 * @brief Look up an SD card descriptor by index.
 *
 * @param num Zero-based index (0 to sd_get_num()-1).
 *
 * @return Pointer to the sd_card_t descriptor, or NULL if num is out of range.
 *
 * @note The returned pointer is into a static array in hw_config.c.
 *       Do not free it.  Concurrent modification of the descriptor requires
 *       the mutex embedded in sd_card_t.
 */
sd_card_t *sd_get_by_num(size_t num);

/**
 * @brief Return the number of configured SPI bus instances.
 *
 * @return Count of spi_t entries in the hw_config.c table.
 *         Always 1 for this board.
 */
size_t spi_get_num();

/**
 * @brief Look up an SPI bus descriptor by index.
 *
 * @param num Zero-based index (0 to spi_get_num()-1).
 *
 * @return Pointer to the spi_t descriptor, or NULL if num is out of range.
 *
 * @note The returned pointer is into a static array in hw_config.c.
 *       Do not free it.
 */
spi_t *spi_get_by_num(size_t num);

#ifdef __cplusplus
}
#endif

/* [] END OF FILE */
