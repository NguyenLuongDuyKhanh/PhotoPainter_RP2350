#ifndef WIFI_AP_SCAN_H
#define WIFI_AP_SCAN_H

#include <stdbool.h>
#include <stddef.h>

typedef void (*wifi_ap_scan_ready_callback)(const char *ssid,
                                           const char *password,
                                           const char *ip_address);

bool wifi_ap_scan_wait_for_client(char *selected_ssid, size_t ssid_capacity,
                                 char *selected_password,
                                 size_t password_capacity,
                                 bool *update_requested,
                                 wifi_ap_scan_ready_callback on_ap_ready);

#endif
