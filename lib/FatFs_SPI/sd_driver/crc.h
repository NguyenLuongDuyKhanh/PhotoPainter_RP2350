/* crc.h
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
/* Derived from:
 * SD/MMC File System Library
 * Copyright (c) 2016 Neil Thiessen
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/**
 * @file crc.h
 * @brief CRC-7 and CRC-16 checksum functions for SD card SPI communication.
 *
 * @details
 * The SD SPI protocol uses two CRC algorithms:
 * - CRC-7  (polynomial x^7 + x^3 + 1, also written 0x09): appended to every
 *   6-byte SD command packet (bits 6:0 of the final byte, bit 0 = end-bit 1).
 * - CRC-16 (CRC-CCITT, polynomial x^16 + x^12 + x^5 + 1, also written 0x1021):
 *   appended to every 512-byte data block (2 bytes, big-endian).
 *
 * CRC checking is conditionally compiled: define SD_CRC_ENABLED=1 (default) to
 * enable it, or SD_CRC_ENABLED=0 to skip checksum verification and generation.
 * Both functions use a 256-entry lookup table for performance.
 *
 * @see crc.c for the lookup-table implementations.
 */

#ifndef SD_CRC_H
#define SD_CRC_H

#include <stddef.h>

/**
 * @brief Compute a CRC-7 checksum over a byte array.
 *
 * @details Uses a 256-entry lookup table derived from the polynomial
 * x^7 + x^3 + 1.  This checksum is placed in bits 6:0 of the last byte of
 * every SD SPI command packet; the caller must shift the result left by one
 * and OR in the end-bit (0x01) before writing it to the packet.
 *
 * Example — compute the CRC for a 5-byte CMD0 packet (before the CRC byte):
 * @code
 * char cmd0[5] = {0x40, 0x00, 0x00, 0x00, 0x00};
 * char crc = (crc7(cmd0, 5) << 1) | 0x01;  // expected: 0x95
 * @endcode
 *
 * @param data   Pointer to the input byte array.  Must not be NULL.
 * @param length Number of bytes to process.
 *
 * @return 7-bit CRC value in bits 6:0 (bit 7 is always 0).
 *
 * @note Pure function with no side effects; safe to call from any context.
 */
char crc7(const char* data, int length);

/**
 * @brief Compute a CRC-16/CCITT checksum over a byte array.
 *
 * @details Uses a 256-entry lookup table derived from the polynomial
 * x^16 + x^12 + x^5 + 1 (0x1021), initial value 0x0000.  The resulting
 * 16-bit checksum is transmitted big-endian (high byte first) after each
 * 512-byte data block on the SD SPI bus.
 *
 * Example — verify a received 512-byte block and its 2-byte CRC:
 * @code
 * uint16_t received_crc = (raw[512] << 8) | raw[513];
 * uint16_t computed = (uint16_t)crc16(raw, 512);
 * if (computed != received_crc) { // CRC error }
 * @endcode
 *
 * @param data   Pointer to the input byte array.  Must not be NULL.
 * @param length Number of bytes to process.
 *
 * @return 16-bit CRC value.
 *
 * @note Pure function with no side effects; safe to call from any context.
 * @note For large streaming data, use update_crc16() to avoid reprocessing
 *       previously seen bytes.
 */
unsigned short crc16(const char* data, int length);

/**
 * @brief Incrementally update a running CRC-16/CCITT checksum.
 *
 * @details Extends an existing CRC-16 value with additional bytes.  Useful
 * when data arrives in multiple chunks and re-computing from scratch would
 * be inefficient.
 *
 * Example — compute CRC over two separate buffers:
 * @code
 * unsigned short crc = 0;
 * update_crc16(&crc, header, header_len);
 * update_crc16(&crc, payload, payload_len);
 * // crc now equals crc16(combined, header_len + payload_len)
 * @endcode
 *
 * @param pCrc16 Pointer to the running CRC value.  Initialise to 0 before
 *               the first call.  Must not be NULL.
 * @param data   Input bytes for this chunk.  Must not be NULL.
 * @param length Number of bytes in this chunk.
 *
 * @note Pure function in terms of side effects (only *pCrc16 is modified).
 *       Safe to call from any context.
 */
void update_crc16(unsigned short *pCrc16, const char data[], size_t length);

#endif

/* [] END OF FILE */
