#ifndef JSON_SAMPLE_H
#define JSON_SAMPLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int create_sample_json_file(void);
int ensure_saved_wifi_file(void);
int saved_wifi_find_by_ssid(const uint8_t *ssid, size_t ssid_length,
                            size_t *credential_index);
int saved_wifi_get_credentials(size_t credential_index, char *ssid,
                               size_t ssid_capacity, char *password,
                               size_t password_capacity);

#ifdef __cplusplus
}
#endif

#endif
