/*****************************************************************************
* | File      	:   GUI_BMPfile.h
* | Author      :   Waveshare team
* | Function    :   Hardware underlying interface
* | Info        :
*                   Used to shield the underlying layers of each master
*                   and enhance portability
*----------------
* |	This version:   V1.0
* | Date        :   2022-10-11
* | Info        :   
* -----------------------------------------------------------------------------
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
#include "GUI_BMPfile.h"
#include "GUI_Paint.h"
#include "DEV_Config.h"
#include "Debug.h"
#include "log.h"
#include "../Configuration/configuration_manager.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "f_util.h"
#include "ff.h"

static UBYTE bmp_read_error(FIL *file, const char *message)
{
    LOG_ERROR("%s", message);
    FRESULT close_result = f_close(file);
    if (close_result != FR_OK) {
        LOG_ERROR("Unable to close invalid BMP (%d)", close_result);
    }
    return 1;
}

UBYTE GUI_ReadBmp_RGB_7Color(const char *path, UWORD Xstart, UWORD Ystart)
{
    BMPFILEHEADER bmpFileHeader;
    BMPINFOHEADER bmpInfoHeader;
    FIL fil = {0};
    UINT br;
    LOG_INFO("open %s", path);
    FRESULT fr = f_open(&fil, path, FA_READ);
    if (fr != FR_OK) {
        LOG_ERROR("f_open(%s) error: %s (%d)", path, FRESULT_str(fr), fr);
        return 1;
    }

    fr = f_read(&fil, &bmpFileHeader, sizeof(bmpFileHeader), &br);
    if (fr != FR_OK || br != sizeof(bmpFileHeader)) {
        return bmp_read_error(&fil, "Unable to read the BMP file header");
    }
    fr = f_read(&fil, &bmpInfoHeader, sizeof(bmpInfoHeader), &br);
    if (fr != FR_OK || br != sizeof(bmpInfoHeader)) {
        return bmp_read_error(&fil, "Unable to read the BMP information header");
    }

    int32_t width = bmpInfoHeader.biWidth;
    int32_t signed_height = bmpInfoHeader.biHeight;
    if (bmpFileHeader.bType != 0x4d42 ||
        bmpInfoHeader.biInfoSize < sizeof(bmpInfoHeader) ||
        width <= 0 || signed_height == 0 || signed_height == INT32_MIN ||
        bmpInfoHeader.biPlanes != 1 || bmpInfoHeader.biBitCount != 24 ||
        bmpInfoHeader.biCompression != 0) {
        return bmp_read_error(&fil, "Unsupported or malformed BMP header");
    }

    uint32_t height = (uint32_t)(signed_height < 0
                                     ? -signed_height
                                     : signed_height);
    if (!((width == 800 && height == 480) ||
          (width == 480 && height == 800))) {
        return bmp_read_error(
            &fil, "BMP dimensions must be 800x480 or 480x800");
    }

    uint64_t row_stride = (((uint64_t)(uint32_t)width * 3u) + 3u) & ~3ull;
    uint64_t pixel_data_end = (uint64_t)bmpFileHeader.bOffset +
                              row_stride * height;
    if (bmpFileHeader.bOffset < sizeof(bmpFileHeader) + sizeof(bmpInfoHeader) ||
        pixel_data_end > (uint64_t)f_size(&fil)) {
        return bmp_read_error(&fil, "BMP pixel data is truncated or invalid");
    }

    UWORD rotation = (uint32_t)width > height ? ROTATE_0 : ROTATE_90;
    rotation = (UWORD)((rotation + config_get_image_rotation_degrees()) % 360u);
    Paint_SetRotate(rotation);

    if ((uint32_t)Xstart + (uint32_t)width > Paint.Width ||
        (uint32_t)Ystart + height > Paint.Height) {
        return bmp_read_error(&fil, "BMP dimensions exceed the display area");
    }

    LOG_INFO("BMP pixels = %ld * %lu", (long)width, (unsigned long)height);
    fr = f_lseek(&fil, bmpFileHeader.bOffset);
    if (fr != FR_OK) {
        return bmp_read_error(&fil, "Unable to seek to BMP pixel data");
    }

    bool top_down = signed_height < 0;
    UBYTE pixel[3];
    for (uint32_t file_y = 0; file_y < height; ++file_y) {
        uint32_t image_y = top_down ? file_y : height - 1 - file_y;
        for (int32_t x = 0; x < width; ++x) {
            fr = f_read(&fil, pixel, sizeof(pixel), &br);
            if (fr != FR_OK || br != sizeof(pixel)) {
                return bmp_read_error(&fil, "BMP pixel data ended unexpectedly");
            }

            UBYTE color;
            if (pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0) {
                color = 0;
            } else if (pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 255) {
                color = 1;
            } else if (pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0) {
                color = 2;
            } else if (pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 0) {
                color = 3;
            } else if (pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 255) {
                color = 4;
            } else if (pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 255) {
                color = 5;
            } else if (pixel[0] == 0 && pixel[1] == 128 && pixel[2] == 255) {
                color = 6;
            } else {
                LOG_ERROR("BMP has a non-palette color at (%ld, %lu)",
                          (long)x, (unsigned long)image_y);
                return bmp_read_error(
                    &fil, "BMP contains a color outside the seven-color palette");
            }

            Paint_SetPixel(Xstart + (UWORD)(width - 1 - x),
                           Ystart + (UWORD)image_y, color);
        }

        if (file_y + 1 < height) {
            FSIZE_t next_row = (FSIZE_t)((uint64_t)bmpFileHeader.bOffset +
                                         (uint64_t)(file_y + 1) * row_stride);
            fr = f_lseek(&fil, next_row);
            if (fr != FR_OK) {
                return bmp_read_error(&fil, "Unable to seek to the next BMP row");
            }
        }
        watchdog_update();
    }

    fr = f_close(&fil);
    if (fr != FR_OK) {
        LOG_ERROR("Unable to close BMP file (%d)", fr);
        return 1;
    }
    return 0;
}


