#include "wifi_ap_setup_display.h"

#include <stdio.h>
#include <stdlib.h>

#include "../e-Paper/EPD_7in3f.h"
#include "../Configuration/configuration_manager.h"
#include "GUI_Paint.h"
#include "log.h"
#include "qrcodegen.h"

#define QR_CODE_MAX_VERSION 10
#define QR_CODE_BUFFER_SIZE qrcodegen_BUFFER_LEN_FOR_VERSION(QR_CODE_MAX_VERSION)
#define QR_CODE_BOX_SIZE 180

static bool draw_qr_code(const char *payload, UWORD x, UWORD y)
{
    static uint8_t qr_buffer[QR_CODE_BUFFER_SIZE];
    static uint8_t temp_buffer[QR_CODE_BUFFER_SIZE];

    if (!qrcodegen_encodeText(payload, temp_buffer, qr_buffer, qrcodegen_Ecc_LOW, 1,
                              QR_CODE_MAX_VERSION, qrcodegen_Mask_AUTO, false))
    {
        return false;
    }

    int module_count = qrcodegen_getSize(qr_buffer);
    int module_size = QR_CODE_BOX_SIZE / (module_count + 8);
    if (module_size < 1)
    {
        return false;
    }

    int rendered_size = (module_count + 8) * module_size;
    int left = (int)x + (QR_CODE_BOX_SIZE - rendered_size) / 2 + 4 * module_size;
    int top = (int)y + (QR_CODE_BOX_SIZE - rendered_size) / 2 + 4 * module_size;
    for (int row = 0; row < module_count; ++row)
    {
        int column = 0;
        while (column < module_count)
        {
            while (column < module_count && !qrcodegen_getModule(qr_buffer, column, row))
            {
                ++column;
            }

            int run_start = column;
            while (column < module_count && qrcodegen_getModule(qr_buffer, column, row))
            {
                ++column;
            }

            if (run_start < column)
            {
                UWORD x_start = (UWORD)(left + run_start * module_size);
                UWORD y_start = (UWORD)(top + row * module_size);
                UWORD x_end = (UWORD)(left + column * module_size);
                UWORD y_end = (UWORD)(y_start + module_size);
                Paint_ClearWindows(x_start, y_start, x_end, y_end, EPD_7IN3F_BLACK);
            }
        }
    }
    return true;
}

bool display_wifi_ap_setup(const char *ssid, const char *password, const char *ip_address)
{
    if (!ssid || !password || !ip_address)
    {
        LOG_ERROR("Wi-Fi setup display requires SSID, password, and IP address");
        return false;
    }

    char wifi_payload[256];
    int wifi_payload_length =
        snprintf(wifi_payload, sizeof(wifi_payload), "WIFI:T:WPA;S:%s;P:%s;;", ssid, password);
    if (wifi_payload_length < 0 || (size_t)wifi_payload_length >= sizeof(wifi_payload))
    {
        LOG_ERROR("Wi-Fi credentials are too long for the setup QR code");
        return false;
    }

    char page_url[40];
    int page_url_length = snprintf(page_url, sizeof(page_url), "http://%s/", ip_address);
    if (page_url_length < 0 || (size_t)page_url_length >= sizeof(page_url))
    {
        LOG_ERROR("Wi-Fi setup URL is too long for its QR code");
        return false;
    }

    const size_t image_size = (EPD_7IN3F_WIDTH / 2) * EPD_7IN3F_HEIGHT;
    UBYTE *image = malloc(image_size);
    if (!image)
    {
        LOG_ERROR("Failed to allocate Wi-Fi setup display buffer");
        return false;
    }

    EPD_7IN3F_Init();
    Paint_NewImage(image, EPD_7IN3F_WIDTH, EPD_7IN3F_HEIGHT, ROTATE_0, EPD_7IN3F_WHITE);
    Paint_SetRotate(config_get_image_rotation_degrees());
    Paint_SetScale(7);
    Paint_SelectImage(image);
    Paint_Clear(EPD_7IN3F_WHITE);

    Paint_DrawString_EN(24, 16, "PhotoPainter Wi-Fi setup", &Font24, EPD_7IN3F_BLACK,
                        EPD_7IN3F_WHITE);
    Paint_DrawString_EN(24, 66, "1. Scan to join this Wi-Fi network", &Font16, EPD_7IN3F_BLACK,
                        EPD_7IN3F_WHITE);
    Paint_DrawString_EN(424, 66, "2. Open the setup page", &Font16, EPD_7IN3F_BLACK,
                        EPD_7IN3F_WHITE);

    bool wifi_qr_drawn = draw_qr_code(wifi_payload, 24, 96);
    if (!wifi_qr_drawn)
    {
        LOG_ERROR("Failed to generate Wi-Fi access-point QR code");
    }
    Paint_DrawString_EN(220, 130, "Network:", &Font16, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(220, 158, ssid, &Font20, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(220, 198, "Password:", &Font16, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(220, 226, password, &Font20, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);

    bool page_qr_drawn = draw_qr_code(page_url, 424, 96);
    if (!page_qr_drawn)
    {
        LOG_ERROR("Failed to generate Wi-Fi setup page QR code");
    }
    Paint_DrawString_EN(620, 132, "Open:", &Font16, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(620, 158, page_url, &Font8, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(620, 198, "After joining,", &Font12, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(620, 216, "select a saved", &Font12, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(620, 234, "Wi-Fi network.", &Font12, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);

    Paint_DrawString_EN(24, 326, "Keep your phone connected while selecting a saved network.",
                        &Font16, EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);
    Paint_DrawString_EN(24, 360, "The setup page scans nearby networks every 10 seconds.", &Font16,
                        EPD_7IN3F_BLACK, EPD_7IN3F_WHITE);

    EPD_7IN3F_Display(image);
    EPD_7IN3F_Sleep();
    free(image);
    return wifi_qr_drawn && page_qr_drawn;
}
