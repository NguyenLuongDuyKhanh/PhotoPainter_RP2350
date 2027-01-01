#include "lvgl_clock.h"

#include "../e-Paper/EPD_7in3f.h"
#include "../Configuration/configuration_manager.h"
#include "GUI_Paint.h"
#include "log.h"
#include "lvgl.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define LVGL_CLOCK_BUFFER_ROWS 20
#define VIETNAM_UTC_OFFSET_SECONDS (7 * 60 * 60)

static lv_color_t draw_buffer[EPD_7IN3F_WIDTH * LVGL_CLOCK_BUFFER_ROWS];

static void clock_flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels)
{
    uint32_t pixel_index = 0;
    for (lv_coord_t y = area->y1; y <= area->y2; y++) {
        for (lv_coord_t x = area->x1; x <= area->x2; x++) {
            UWORD color = lv_color_brightness(pixels[pixel_index++]) < 128
                ? EPD_7IN3F_BLACK
                : EPD_7IN3F_WHITE;
            Paint_SetPixel((UWORD)x, (UWORD)y, color);
        }
    }
    lv_disp_flush_ready(driver);
}

bool display_ntp_clock(time_t epoch)
{
    time_t vietnam_epoch = epoch + VIETNAM_UTC_OFFSET_SECONDS;
    struct tm *vietnam_time = gmtime(&vietnam_epoch);
    if (!vietnam_time) {
        LOG_ERROR("Failed to convert NTP time to Vietnam time");
        return false;
    }

    char clock_text[6];
    if (strftime(clock_text, sizeof(clock_text), "%H:%M", vietnam_time) != 5) {
        LOG_ERROR("Failed to format Vietnam clock time");
        return false;
    }

    const size_t image_size = (EPD_7IN3F_WIDTH / 2) * EPD_7IN3F_HEIGHT;
    UBYTE *image = malloc(image_size);
    if (!image) {
        LOG_ERROR("Failed to allocate clock image buffer");
        return false;
    }

    EPD_7IN3F_Init();
    Paint_NewImage(image, EPD_7IN3F_WIDTH, EPD_7IN3F_HEIGHT, ROTATE_0, EPD_7IN3F_WHITE);
    Paint_SetRotate(config_get_image_rotation_degrees());
    Paint_SetScale(7);
    Paint_SelectImage(image);
    Paint_Clear(EPD_7IN3F_WHITE);

    lv_init();
    static lv_disp_draw_buf_t display_buffer;
    static lv_disp_drv_t display_driver;
    lv_disp_draw_buf_init(&display_buffer, draw_buffer, NULL,
                          EPD_7IN3F_WIDTH * LVGL_CLOCK_BUFFER_ROWS);
    lv_disp_drv_init(&display_driver);
    display_driver.hor_res = EPD_7IN3F_WIDTH;
    display_driver.ver_res = EPD_7IN3F_HEIGHT;
    display_driver.draw_buf = &display_buffer;
    display_driver.flush_cb = clock_flush;
    if (!lv_disp_drv_register(&display_driver)) {
        LOG_ERROR("Failed to register LVGL clock display");
        EPD_7IN3F_Sleep();
        free(image);
        return false;
    }

    lv_obj_t *screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_t *label = lv_label_create(screen);
    lv_label_set_text(label, clock_text);
    lv_obj_set_style_text_color(label, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
    lv_refr_now(NULL);

    EPD_7IN3F_Display(image);
    EPD_7IN3F_Sleep();
    free(image);
    return true;
}
