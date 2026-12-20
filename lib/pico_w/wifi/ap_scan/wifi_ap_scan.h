#ifndef WIFI_AP_SCAN_H
#define WIFI_AP_SCAN_H

#include <stdbool.h>
#include <stddef.h>

bool wifi_ap_scan_wait_for_client(char *selected_ssid, size_t ssid_capacity,
                                 char *selected_password,
                                 size_t password_capacity);

#endif
