#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

#include "lwip/apps/httpd.h"
#include "lwip/ip4_addr.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"

#include "dhcpserver.h"
#include "dnsserver.h"
#include "log.h"
#include "json_sample.h"
#include "wifi_ap_scan.h"

#define AP_SSID "picow_test"
#define AP_PASSWORD "password"
#define CLIENT_WAIT_MS 20000
#define SCAN_INTERVAL_MS 10000
#define MAX_SCAN_RESULTS 32
#define SCAN_HTML_CAPACITY 12288
#define AP_CLIENT_CAPACITY 16

typedef enum {
    CONNECTION_STATUS_IDLE,
    CONNECTION_STATUS_CONNECTING,
    CONNECTION_STATUS_FAILED
} connection_status_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[32];
    uint8_t ssid_length;
    int16_t rssi;
    uint16_t channel;
    uint32_t auth_mode;
} wifi_scan_entry_t;

static char pending_results[SCAN_HTML_CAPACITY];
static size_t pending_results_length;
static char displayed_results[SCAN_HTML_CAPACITY];
static size_t displayed_results_length;
static wifi_scan_entry_t scan_results[MAX_SCAN_RESULTS];
static unsigned int stored_result_count;
static unsigned int omitted_result_count;
static bool scan_started;
static bool connect_requested;
static size_t requested_credential_index;
static volatile connection_status_t connection_status;
static absolute_time_t next_scan_time;

static const char *ssi_tags[] = {"networks", "connection"};

static const char *connect_cgi_handler(int index, int parameter_count,
                                       char *parameter_names[],
                                       char *parameter_values[]);

static tCGI cgi_handlers[] = {
    {"/connect.cgi", connect_cgi_handler}
};

static void append_escaped_ssid(const uint8_t *ssid, uint8_t ssid_length);

static void append_text(char *buffer, size_t capacity, size_t *length,
                        const char *format, ...) {
    if (*length >= capacity - 1) {
        return;
    }

    va_list args;
    va_start(args, format);
    int written = vsnprintf(buffer + *length, capacity - *length, format, args);
    va_end(args);

    if (written < 0) {
        return;
    }
    if ((size_t)written >= capacity - *length) {
        *length = capacity - 1;
    } else {
        *length += (size_t)written;
    }
}

static void finish_scan(void) {
    pending_results_length = 0;
    pending_results[0] = '\0';

    if (stored_result_count == 0 && omitted_result_count == 0) {
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<li class=\"empty\">No networks found.</li>\n");
    }

    for (unsigned int i = 0; i < stored_result_count; ++i) {
        const wifi_scan_entry_t *entry = &scan_results[i];
        size_t saved_credential_index = 0;
        bool is_saved = saved_wifi_find_by_ssid(
                            entry->ssid, entry->ssid_length,
                            &saved_credential_index) == 1;
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<li class=\"network\"><div class=\"network-heading\"><strong class=\"ssid\">");
        if (entry->ssid_length) {
            append_escaped_ssid(entry->ssid, entry->ssid_length);
        } else {
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length, "Hidden network");
        }
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length, "</strong>");
        if (is_saved) {
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        " <span class=\"saved\">Saved</span>");
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        "<form class=\"connect-form\" action=\"/connect.cgi\" method=\"get\">"
                        "<input type=\"hidden\" name=\"network\" value=\"%u\">"
                        "<button type=\"submit\">Connect</button></form>",
                        (unsigned int)saved_credential_index);
        }
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "</div><div class=\"network-details\"><span class=\"signal\">%d dBm</span>"
                    "<span>Channel %u</span><span class=\"security\">%s</span><code>"
                    "%02x:%02x:%02x:%02x:%02x:%02x</code></div></li>\n",
                    entry->rssi, entry->channel,
                    entry->auth_mode == CYW43_AUTH_OPEN ? "Open" : "Secured",
                    entry->bssid[0], entry->bssid[1], entry->bssid[2],
                    entry->bssid[3], entry->bssid[4], entry->bssid[5]);
    }

    if (omitted_result_count > 0) {
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<li class=\"note\">%u additional access point(s) omitted.</li>\n",
                    omitted_result_count);
    }

    memcpy(displayed_results, pending_results, pending_results_length + 1);
    displayed_results_length = pending_results_length;
    scan_started = false;
    next_scan_time = make_timeout_time_ms(SCAN_INTERVAL_MS);
    LOG_INFO("Wi-Fi scan complete: %u unique access point(s)",
             stored_result_count + omitted_result_count);
}

static void append_escaped_ssid(const uint8_t *ssid, uint8_t ssid_length) {
    for (uint8_t i = 0; i < ssid_length; ++i) {
        switch (ssid[i]) {
            case '&':
                append_text(pending_results, sizeof(pending_results),
                            &pending_results_length, "&amp;");
                break;
            case '<':
                append_text(pending_results, sizeof(pending_results),
                            &pending_results_length, "&lt;");
                break;
            case '>':
                append_text(pending_results, sizeof(pending_results),
                            &pending_results_length, "&gt;");
                break;
            case '"':
                append_text(pending_results, sizeof(pending_results),
                            &pending_results_length, "&quot;");
                break;
            case '\'':
                append_text(pending_results, sizeof(pending_results),
                            &pending_results_length, "&#39;");
                break;
            default:
                if (ssid[i] >= 0x20 && ssid[i] < 0x7f) {
                    append_text(pending_results, sizeof(pending_results),
                                &pending_results_length, "%c", ssid[i]);
                } else if (ssid[i] >= 0x80) {
                    append_text(pending_results, sizeof(pending_results),
                                &pending_results_length, "&#x%02X;", ssid[i]);
                }
                break;
        }
    }
}

static int scan_result(void *env, const cyw43_ev_scan_result_t *result) {
    (void)env;

    if (!result) {
        return 0;
    }

    for (unsigned int i = 0; i < stored_result_count; ++i) {
        wifi_scan_entry_t *entry = &scan_results[i];
        if (memcmp(entry->bssid, result->bssid, sizeof(entry->bssid)) == 0) {
            if (result->rssi > entry->rssi) {
                entry->rssi = result->rssi;
            }
            return 0;
        }
    }

    if (stored_result_count == MAX_SCAN_RESULTS) {
        ++omitted_result_count;
        return 0;
    }

    wifi_scan_entry_t *entry = &scan_results[stored_result_count++];
    memcpy(entry->bssid, result->bssid, sizeof(entry->bssid));
    entry->ssid_length = result->ssid_len;
    if (entry->ssid_length > sizeof(entry->ssid)) {
        entry->ssid_length = sizeof(entry->ssid);
    }
    memcpy(entry->ssid, result->ssid, entry->ssid_length);
    entry->rssi = result->rssi;
    entry->channel = result->channel;
    entry->auth_mode = result->auth_mode;
    return 0;
}

static u16_t ssi_handler(int index, char *insert, int insert_length
#if LWIP_HTTPD_SSI_MULTIPART
                         , uint16_t current_tag_part, uint16_t *next_tag_part
#endif
) {
    if (insert_length <= 0) {
        return 0;
    }

    if (index == 1) {
        const char *status_message = "Select a saved network to connect.";
        if (connection_status == CONNECTION_STATUS_CONNECTING) {
            status_message = "Connecting to the selected Wi-Fi network...";
        } else if (connection_status == CONNECTION_STATUS_FAILED) {
            status_message = "Connection failed. Check the signal and try again.";
        }
        int written = snprintf(insert, (size_t)insert_length, "%s",
                               status_message);
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index != 0) {
        return 0;
    }

#if LWIP_HTTPD_SSI_MULTIPART
    size_t offset = current_tag_part;
    if (offset >= displayed_results_length) {
        return 0;
    }
    size_t remaining = displayed_results_length - offset;
    size_t chunk_capacity = (size_t)(insert_length - 1);
    size_t copy_length = remaining < chunk_capacity ? remaining : chunk_capacity;
    memcpy(insert, displayed_results + offset, copy_length);
    insert[copy_length] = '\0';
    if (copy_length < remaining) {
        *next_tag_part = (uint16_t)(offset + copy_length);
    }
    return (u16_t)copy_length;
#else
    size_t copy_length = displayed_results_length < (size_t)(insert_length - 1)
                             ? displayed_results_length
                             : (size_t)(insert_length - 1);
    memcpy(insert, displayed_results, copy_length);
    insert[copy_length] = '\0';
    return (u16_t)copy_length;
#endif
}

static const char *connect_cgi_handler(int index, int parameter_count,
                                       char *parameter_names[],
                                       char *parameter_values[]) {
    (void)index;
    bool found_network = false;
    bool valid_network = true;
    size_t credential_index = 0;

    for (int i = 0; i < parameter_count; ++i) {
        if (!parameter_names[i] ||
            strcmp(parameter_names[i], "network") != 0) {
            continue;
        }
        if (found_network || parameter_values[i] == NULL ||
            parameter_values[i][0] == '\0') {
            valid_network = false;
            break;
        }

        found_network = true;
        for (const char *digit = parameter_values[i]; *digit != '\0'; ++digit) {
            if (*digit < '0' || *digit > '9') {
                valid_network = false;
                break;
            }
            size_t value = (size_t)(*digit - '0');
            if (credential_index > (SIZE_MAX - value) / 10) {
                valid_network = false;
                break;
            }
            credential_index = credential_index * 10 + value;
        }
        if (!valid_network) {
            break;
        }
    }

    if (!found_network || !valid_network) {
        connection_status = CONNECTION_STATUS_FAILED;
        return "/index.shtml";
    }

    if (!connect_requested) {
        requested_credential_index = credential_index;
        connect_requested = true;
        connection_status = CONNECTION_STATUS_CONNECTING;
    }
    return "/index.shtml";
}

static void start_scan(void) {
    pending_results_length = 0;
    pending_results[0] = '\0';
    stored_result_count = 0;
    omitted_result_count = 0;

    cyw43_wifi_scan_options_t options = {0};
    int error = cyw43_wifi_scan(&cyw43_state, &options, NULL, scan_result);
    if (error == 0) {
        scan_started = true;
        LOG_INFO("Wi-Fi scan started");
    } else {
        append_text(displayed_results, sizeof(displayed_results),
                    &displayed_results_length,
                    "<li class=\"empty\">Unable to start Wi-Fi scan (error %d).</li>\n", error);
        displayed_results[displayed_results_length] = '\0';
        LOG_ERROR("Failed to start Wi-Fi scan: %d", error);
        next_scan_time = make_timeout_time_ms(SCAN_INTERVAL_MS);
    }
}

static int connected_client_count(void) {
    uint8_t macs[AP_CLIENT_CAPACITY * 6];
    int count = AP_CLIENT_CAPACITY;
    cyw43_wifi_ap_get_stas(&cyw43_state, &count, macs);
    return count;
}

static bool connect_saved_network(size_t credential_index, char *ssid,
                                  size_t ssid_capacity, char *password,
                                  size_t password_capacity) {
    if (saved_wifi_get_credentials(credential_index, ssid, ssid_capacity,
                                   password, password_capacity) != 0) {
        LOG_ERROR("Unable to load selected saved Wi-Fi credentials");
        connection_status = CONNECTION_STATUS_FAILED;
        return false;
    }

    LOG_INFO("Connecting to saved Wi-Fi network: %s", ssid);
    cyw43_arch_enable_sta_mode();
    netif_set_default(&cyw43_state.netif[CYW43_ITF_STA]);
    int error = cyw43_arch_wifi_connect_timeout_ms(
        ssid, password, CYW43_AUTH_WPA2_AES_PSK, 30000);
    if (error != 0) {
        LOG_ERROR("Failed to connect to saved Wi-Fi network (error %d)", error);
        cyw43_arch_disable_sta_mode();
        netif_set_default(&cyw43_state.netif[CYW43_ITF_AP]);
        connection_status = CONNECTION_STATUS_FAILED;
        return false;
    }

    LOG_INFO("Connected to saved Wi-Fi network: %s", ssid);
    return true;
}

static bool serve_scan_page(char *selected_ssid, size_t ssid_capacity,
                            char *selected_password,
                            size_t password_capacity) {
    if (ensure_saved_wifi_file() != 0) {
        LOG_ERROR("Unable to create or validate save_wifi.json; continuing with Wi-Fi scan page");
    }

    cyw43_arch_lwip_begin();
    httpd_init();
    http_set_ssi_handler(ssi_handler, ssi_tags,
                         sizeof(ssi_tags) / sizeof(ssi_tags[0]));
    http_set_cgi_handlers(cgi_handlers,
                          sizeof(cgi_handlers) / sizeof(cgi_handlers[0]));
    cyw43_arch_lwip_end();

    const char *initial_results =
        "<li class=\"empty\">Scanning for Wi-Fi networks...</li>\n";
    displayed_results_length = strlen(initial_results);
    memcpy(displayed_results, initial_results, displayed_results_length + 1);
    start_scan();

    LOG_INFO("Client connected; open http://192.168.4.1/ for Wi-Fi scan results");
    while (true) {
        cyw43_arch_poll();
        if (connect_requested &&
            (!scan_started || !cyw43_wifi_scan_active(&cyw43_state))) {
            if (scan_started) {
                finish_scan();
            }
            size_t credential_index = requested_credential_index;
            connect_requested = false;
            if (connect_saved_network(credential_index, selected_ssid,
                                      ssid_capacity, selected_password,
                                      password_capacity)) {
                return true;
            }
        }
        if (scan_started && !cyw43_wifi_scan_active(&cyw43_state)) {
            finish_scan();
        }
        if (!scan_started &&
            absolute_time_diff_us(get_absolute_time(), next_scan_time) <= 0) {
            start_scan();
        }
        sleep_ms(50);
    }
}

bool wifi_ap_scan_wait_for_client(char *selected_ssid, size_t ssid_capacity,
                                  char *selected_password,
                                  size_t password_capacity) {
    if (!selected_ssid || !selected_password || ssid_capacity == 0 ||
        password_capacity == 0) {
        LOG_ERROR("Wi-Fi setup requires valid credential output buffers");
        return false;
    }
    selected_ssid[0] = '\0';
    selected_password[0] = '\0';
    connect_requested = false;
    connection_status = CONNECTION_STATUS_IDLE;

    if (cyw43_arch_init()) {
        LOG_ERROR("Failed to initialize Wi-Fi; continuing normal startup");
        return false;
    }

    cyw43_arch_enable_ap_mode(AP_SSID, AP_PASSWORD, CYW43_AUTH_WPA2_AES_PSK);

#if LWIP_IPV6
#define IP(x) ((x).u_addr.ip4)
#else
#define IP(x) (x)
#endif
    ip4_addr_t mask;
    ip4_addr_t gateway;
    IP(gateway).addr = PP_HTONL(CYW43_DEFAULT_IP_AP_ADDRESS);
    IP(mask).addr = PP_HTONL(CYW43_DEFAULT_IP_MASK);
#undef IP

    dhcp_server_t dhcp_server;
    dns_server_t dns_server;
    dhcp_server_init(&dhcp_server, &cyw43_state.netif[CYW43_ITF_AP],
                     (ip_addr_t *)&gateway, (ip_addr_t *)&mask);
    dns_server_init(&dns_server, &cyw43_state.netif[CYW43_ITF_AP],
                    (ip_addr_t *)&gateway);

    LOG_INFO("Temporary access point started");
    LOG_INFO("SSID: %s", AP_SSID);
    LOG_INFO("Password: %s", AP_PASSWORD);
    LOG_INFO("Connect and open http://192.168.4.1/ within 20 seconds");

    absolute_time_t deadline = make_timeout_time_ms(CLIENT_WAIT_MS);
    while (absolute_time_diff_us(get_absolute_time(), deadline) > 0) {
        cyw43_arch_poll();
        if (connected_client_count() > 0) {
            if (serve_scan_page(selected_ssid, ssid_capacity,
                                selected_password, password_capacity)) {
                dns_server_deinit(&dns_server);
                dhcp_server_deinit(&dhcp_server);
                cyw43_arch_disable_ap_mode();
                cyw43_arch_disable_sta_mode();
                cyw43_arch_deinit();
                LOG_INFO("Wi-Fi setup complete; continuing normal startup");
                return true;
            }
        }
        sleep_ms(100);
    }

    dns_server_deinit(&dns_server);
    dhcp_server_deinit(&dhcp_server);
    cyw43_arch_disable_ap_mode();
    cyw43_arch_deinit();
    LOG_INFO("No access-point client connected within 20 seconds; continuing normal startup");
    return false;
}
