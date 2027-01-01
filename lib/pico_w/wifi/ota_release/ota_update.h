#ifndef PHOTO_PAINTER_OTA_UPDATE_H
#define PHOTO_PAINTER_OTA_UPDATE_H

#include <stdbool.h>
#include <time.h>

typedef enum {
    OTA_UPDATE_FAILED,
    OTA_UPDATE_CURRENT,
    OTA_UPDATE_REBOOTING
} ota_update_result_t;

ota_update_result_t ota_update_run(const char *ssid, const char *password,
                                   time_t ntp_epoch);

#endif
