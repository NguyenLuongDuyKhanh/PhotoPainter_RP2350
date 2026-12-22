#include <stdarg.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

#include "lwip/apps/fs.h"
#include "lwip/apps/httpd.h"
#include "lwip/ip4_addr.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"

#include "dhcpserver.h"
#include "dnsserver.h"
#include "ff.h"
#include "hw_config.h"
#include "log.h"
#include "json_sample.h"
#include "wifi_ap_scan.h"

#define AP_SSID "picow_test"
#define AP_PASSWORD "password"
#define CLIENT_WAIT_MS 20000
#define SCAN_INTERVAL_MS 10000
#define MAX_SCAN_RESULTS 32
#define SCAN_HTML_CAPACITY 12288
#define FILE_LIST_HTML_CAPACITY 12288
#define MAX_PIC_FILES 32
#define AP_CLIENT_CAPACITY 16
#define MAX_IMAGE_UPLOAD_SIZE (5u * 1024u * 1024u)
#define MAX_RAW_UPLOAD_SIZE (25u * 1024u * 1024u)
#define N_COLOR_ACT_SIZE 772u
#define MAX_UPLOAD_FILENAME_LENGTH 48
#define UPLOAD_PATH_CAPACITY 80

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

typedef struct {
    void *connection;
    FIL file;
    sd_card_t *card;
    uint32_t expected_size;
    uint32_t received_size;
    char path[UPLOAD_PATH_CAPACITY];
    bool raw;
    bool active;
    bool file_open;
    bool mounted_here;
    bool failed;
} image_upload_t;

typedef struct {
    FIL file;
    sd_card_t *card;
    bool mounted_here;
    bool file_open;
} web_file_t;

static char pending_results[SCAN_HTML_CAPACITY];
static size_t pending_results_length;
static char displayed_results[SCAN_HTML_CAPACITY];
static size_t displayed_results_length;
static wifi_scan_entry_t scan_results[MAX_SCAN_RESULTS];
static unsigned int stored_result_count;
static unsigned int omitted_result_count;
static char file_list_html[FILE_LIST_HTML_CAPACITY];
static size_t file_list_html_length;
static char pic_filenames[MAX_PIC_FILES][FF_LFN_BUF + 1];
static size_t pic_file_count;
static unsigned int omitted_pic_file_count;
static uint32_t pic_file_generation;
static bool scan_started;
static bool connect_requested;
static size_t requested_credential_index;
static volatile connection_status_t connection_status;
static absolute_time_t next_scan_time;
static image_upload_t image_upload;
static char upload_result[128] = "Choose an image to convert and upload.";
static char file_action_result[128] = "Files in the SD-card /pic folder.";
static char ap_ssid[33] = AP_SSID;
static char ap_ip[IP4ADDR_STRLEN_MAX] = "192.168.4.1";

static const char *ssi_tags[] = {
    "networks", "connection", "upload_result", "ap_ssid", "ap_ip", "files",
    "action"};

static const char *connect_cgi_handler(int index, int parameter_count,
                                       char *parameter_names[],
                                       char *parameter_values[]);
static const char *wifi_page_cgi_handler(int index, int parameter_count,
                                         char *parameter_names[],
                                         char *parameter_values[]);
static const char *images_page_cgi_handler(int index, int parameter_count,
                                           char *parameter_names[],
                                           char *parameter_values[]);
static const char *delete_image_cgi_handler(int index, int parameter_count,
                                            char *parameter_names[],
                                            char *parameter_values[]);
static bool extract_upload_filename(const char *request, size_t request_length,
                                   char *filename, size_t filename_capacity,
                                   bool raw);
static bool upload_image_filename_is_valid(const char *filename, bool raw);
static bool is_bmp_filename(const char *filename);
static void set_upload_result(const char *message);
static void finish_image_upload(void);
static bool build_pic_file_list(void);

static tCGI cgi_handlers[] = {
    {"/connect.cgi", connect_cgi_handler},
    {"/wifi", wifi_page_cgi_handler},
    {"/images", images_page_cgi_handler},
    {"/delete_image.cgi", delete_image_cgi_handler}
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

static void append_escaped_html(char *buffer, size_t capacity, size_t *length,
                                const char *text) {
    for (const unsigned char *character = (const unsigned char *)text;
         *character != '\0'; ++character) {
        switch (*character) {
            case '&':
                append_text(buffer, capacity, length, "&amp;");
                break;
            case '<':
                append_text(buffer, capacity, length, "&lt;");
                break;
            case '>':
                append_text(buffer, capacity, length, "&gt;");
                break;
            case '"':
                append_text(buffer, capacity, length, "&quot;");
                break;
            case '\'':
                append_text(buffer, capacity, length, "&#39;");
                break;
            default:
                append_text(buffer, capacity, length, "%c", *character);
                break;
        }
    }
}

static FRESULT mount_web_sd_card(sd_card_t **card, bool *mounted_here) {
    if (!card || !mounted_here) {
        return FR_INVALID_PARAMETER;
    }

    *card = sd_get_by_num(0);
    *mounted_here = false;
    if (!*card) {
        LOG_ERROR("No SD card is configured for the web file browser");
        return FR_NOT_READY;
    }
    if (log_is_active()) {
        return FR_OK;
    }

    FRESULT result = f_mount(&(*card)->fatfs, (*card)->pcName, 1);
    if (result != FR_OK) {
        LOG_ERROR("Unable to mount SD card for web file access (%d)", result);
        return result;
    }
    *mounted_here = true;
    return FR_OK;
}

static bool unmount_web_sd_card(sd_card_t *card, bool mounted_here) {
    if (!mounted_here || !card) {
        return true;
    }

    FRESULT result = f_unmount(card->pcName);
    if (result != FR_OK) {
        LOG_ERROR("Unable to unmount SD card after web file access (%d)",
                  result);
        return false;
    }
    return true;
}

static bool pic_filename_is_safe(const char *filename) {
    size_t length = strlen(filename);
    if (length == 0 || length > FF_LFN_BUF ||
        strcmp(filename, ".") == 0 || strcmp(filename, "..") == 0) {
        return false;
    }

    for (const unsigned char *character = (const unsigned char *)filename;
         *character != '\0'; ++character) {
        if (*character < 0x20 || *character == 0x7f || *character == '/' ||
            *character == '\\' || *character == ':') {
            return false;
        }
    }
    return true;
}

static bool filename_has_extension(const char *filename,
                                   const char *expected_extension) {
    const char *extension = strrchr(filename, '.');
    if (!extension || extension[1] == '\0') {
        return false;
    }

    ++extension;
    size_t extension_length = strlen(extension);
    if (extension_length != strlen(expected_extension)) {
        return false;
    }
    for (size_t i = 0; i < extension_length; ++i) {
        char actual = extension[i];
        char expected = expected_extension[i];
        if (actual >= 'A' && actual <= 'Z') {
            actual = (char)(actual + ('a' - 'A'));
        }
        if (expected >= 'A' && expected <= 'Z') {
            expected = (char)(expected + ('a' - 'A'));
        }
        if (actual != expected) {
            return false;
        }
    }
    return true;
}

static bool is_bmp_filename(const char *filename) {
    return filename_has_extension(filename, "bmp");
}

static bool build_pic_file_list(void) {
    file_list_html_length = 0;
    file_list_html[0] = '\0';
    pic_file_count = 0;
    omitted_pic_file_count = 0;
    ++pic_file_generation;
    if (pic_file_generation == 0) {
        ++pic_file_generation;
    }

    sd_card_t *card = NULL;
    bool mounted_here = false;
    FRESULT result = mount_web_sd_card(&card, &mounted_here);
    if (result != FR_OK) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "The SD card is unavailable.");
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<li class=\"empty\">The SD card is unavailable.</li>");
        return false;
    }

    DIR directory = {0};
    result = f_opendir(&directory, "0:/pic");
    if (result != FR_OK) {
        LOG_ERROR("Unable to open the /pic folder (%d)", result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Unable to open the /pic folder.");
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<li class=\"empty\">Unable to open the /pic folder.</li>");
        if (!unmount_web_sd_card(card, mounted_here)) {
            snprintf(file_action_result, sizeof(file_action_result),
                     "Unable to open /pic or unmount the SD card.");
        }
        return false;
    }

    FILINFO info = {0};
    while ((result = f_readdir(&directory, &info)) == FR_OK &&
           info.fname[0] != '\0') {
        if (info.fattrib & AM_DIR) {
            continue;
        }
        if (!pic_filename_is_safe(info.fname)) {
            ++omitted_pic_file_count;
            continue;
        }
        if (pic_file_count >= MAX_PIC_FILES) {
            ++omitted_pic_file_count;
            continue;
        }

        size_t file_index = pic_file_count;
        size_t item_start = file_list_html_length;
        if (item_start + 96 >= sizeof(file_list_html)) {
            ++omitted_pic_file_count;
            continue;
        }
        snprintf(pic_filenames[file_index], sizeof(pic_filenames[file_index]),
                 "%s", info.fname);
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<li class=\"file-item\"><div class=\"file-meta\">"
                    "<strong class=\"file-name\">");
        append_escaped_html(file_list_html, sizeof(file_list_html),
                            &file_list_html_length,
                            pic_filenames[file_index]);
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "</strong><span class=\"file-size\">%llu bytes</span>"
                    "</div><div class=\"file-actions\">",
                    (unsigned long long)info.fsize);
        if (is_bmp_filename(pic_filenames[file_index])) {
            append_text(file_list_html, sizeof(file_list_html),
                        &file_list_html_length,
                        "<button class=\"preview-button\" type=\"button\" "
                        "data-preview-id=\"%u\" data-preview-generation=\"%lu\">"
                        "Preview</button>",
                        (unsigned int)file_index,
                        (unsigned long)pic_file_generation);
        } else {
            append_text(file_list_html, sizeof(file_list_html),
                        &file_list_html_length,
                        "<span class=\"file-unavailable\">BMP preview only</span>");
        }
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<form class=\"delete-form\" action=\"/delete_image.cgi\" "
                    "method=\"get\"><input type=\"hidden\" name=\"id\" "
                    "value=\"%u\"><input type=\"hidden\" name=\"generation\" "
                    "value=\"%lu\"><button class=\"delete-button\" "
                    "type=\"submit\">Remove</button></form></div></li>",
                    (unsigned int)file_index,
                    (unsigned long)pic_file_generation);

        if (file_list_html_length >= sizeof(file_list_html) - 1 ||
            file_list_html_length + 96 >= sizeof(file_list_html)) {
            file_list_html_length = item_start;
            file_list_html[file_list_html_length] = '\0';
            ++omitted_pic_file_count;
            continue;
        }
        ++pic_file_count;
    }

    FRESULT close_result = f_closedir(&directory);
    if (result != FR_OK) {
        LOG_ERROR("Unable to read the /pic folder (%d)", result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Unable to finish reading the /pic folder.");
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<li class=\"empty\">Unable to finish reading /pic.</li>");
    }
    if (close_result != FR_OK) {
        LOG_ERROR("Unable to close the /pic folder (%d)", close_result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Unable to close the /pic folder.");
    }
    bool unmounted = unmount_web_sd_card(card, mounted_here);
    if (!unmounted) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "The SD card could not be unmounted after reading /pic.");
    }

    if (pic_file_count == 0 && omitted_pic_file_count == 0 &&
        result == FR_OK) {
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<li class=\"empty\">No files found in /pic.</li>");
    }
    if (omitted_pic_file_count > 0) {
        append_text(file_list_html, sizeof(file_list_html),
                    &file_list_html_length,
                    "<li class=\"note\">%u additional file(s) omitted.</li>",
                    omitted_pic_file_count);
    }
    return result == FR_OK && close_result == FR_OK && unmounted;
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

    if (index == 2) {
        int written = snprintf(insert, (size_t)insert_length, "%s",
                               upload_result);
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index == 3 || index == 4) {
        const char *value = index == 3 ? ap_ssid : ap_ip;
        int written = snprintf(insert, (size_t)insert_length, "%s", value);
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index == 6) {
        int written = snprintf(insert, (size_t)insert_length, "%s",
                               file_action_result);
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index != 0 && index != 5) {
        return 0;
    }

    const char *results = index == 0 ? displayed_results : file_list_html;
    size_t results_length =
        index == 0 ? displayed_results_length : file_list_html_length;

#if LWIP_HTTPD_SSI_MULTIPART
    size_t offset = current_tag_part;
    if (offset >= results_length) {
        return 0;
    }
    size_t remaining = results_length - offset;
    size_t chunk_capacity = (size_t)(insert_length - 1);
    size_t copy_length = remaining < chunk_capacity ? remaining : chunk_capacity;
    memcpy(insert, results + offset, copy_length);
    insert[copy_length] = '\0';
    if (copy_length < remaining) {
        *next_tag_part = (uint16_t)(offset + copy_length);
    }
    return (u16_t)copy_length;
#else
    size_t copy_length = results_length < (size_t)(insert_length - 1)
                             ? results_length
                             : (size_t)(insert_length - 1);
    memcpy(insert, results, copy_length);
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

static const char *wifi_page_cgi_handler(int index, int parameter_count,
                                         char *parameter_names[],
                                         char *parameter_values[]) {
    (void)index;
    (void)parameter_count;
    (void)parameter_names;
    (void)parameter_values;
    return "/wifi.shtml";
}

static const char *images_page_cgi_handler(int index, int parameter_count,
                                           char *parameter_names[],
                                           char *parameter_values[]) {
    (void)index;
    (void)parameter_count;
    (void)parameter_names;
    (void)parameter_values;

    snprintf(file_action_result, sizeof(file_action_result),
             "Files in the SD-card /pic folder.");
    build_pic_file_list();
    return "/images.shtml";
}

static bool parse_decimal_id(const char *text, uint32_t *value) {
    if (!text || !*text || !value) {
        return false;
    }

    uint32_t parsed = 0;
    for (const char *digit = text; *digit != '\0'; ++digit) {
        if (*digit < '0' || *digit > '9') {
            return false;
        }
        uint32_t next = (uint32_t)(*digit - '0');
        if (parsed > (UINT32_MAX - next) / 10) {
            return false;
        }
        parsed = parsed * 10 + next;
    }
    *value = parsed;
    return true;
}

static const char *delete_image_cgi_handler(int index, int parameter_count,
                                            char *parameter_names[],
                                            char *parameter_values[]) {
    (void)index;
    bool found_id = false;
    bool found_generation = false;
    bool valid_parameters = true;
    uint32_t id = 0;
    uint32_t generation = 0;

    for (int i = 0; i < parameter_count; ++i) {
        if (!parameter_names[i]) {
            continue;
        }
        if (strcmp(parameter_names[i], "id") == 0) {
            if (found_id || !parse_decimal_id(parameter_values[i], &id)) {
                valid_parameters = false;
                break;
            }
            found_id = true;
        } else if (strcmp(parameter_names[i], "generation") == 0) {
            if (found_generation ||
                !parse_decimal_id(parameter_values[i], &generation)) {
                valid_parameters = false;
                break;
            }
            found_generation = true;
        }
    }

    if (!found_id || !found_generation || !valid_parameters ||
        generation != pic_file_generation || id >= pic_file_count) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "That file is no longer available. Reload the page and try again.");
        build_pic_file_list();
        return "/images.shtml";
    }

    char filename[FF_LFN_BUF + 1];
    snprintf(filename, sizeof(filename), "%s", pic_filenames[id]);
    sd_card_t *card = NULL;
    bool mounted_here = false;
    FRESULT result = mount_web_sd_card(&card, &mounted_here);
    if (result == FR_OK && pic_filename_is_safe(filename)) {
        char path[FF_LFN_BUF + 8];
        int path_length = snprintf(path, sizeof(path), "0:/pic/%s", filename);
        if (path_length < 0 || (size_t)path_length >= sizeof(path)) {
            result = FR_INVALID_NAME;
        } else {
            result = f_unlink(path);
        }
    } else if (result == FR_OK) {
        result = FR_INVALID_NAME;
    }

    bool unmounted = unmount_web_sd_card(card, mounted_here);
    if (result == FR_OK) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "File removed from /pic.");
    } else {
        LOG_ERROR("Unable to remove a file from /pic (%d)", result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Could not remove that file from /pic.");
    }
    if (!unmounted) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "File operation finished, but the SD card could not be unmounted.");
    }
    build_pic_file_list();
    return "/images.shtml";
}

static bool preview_id_from_uri(const char *uri, size_t *file_index) {
    static const char prefix[] = "/preview/";
    if (strncmp(uri, prefix, sizeof(prefix) - 1) != 0) {
        return false;
    }

    const char *separator = uri + sizeof(prefix) - 1;
    const char *dash = strchr(separator, '-');
    if (!dash || dash == separator || (size_t)(dash - separator) > 10) {
        return false;
    }

    char generation_text[11];
    memcpy(generation_text, separator, (size_t)(dash - separator));
    generation_text[dash - separator] = '\0';
    const char *dot = strchr(dash + 1, '.');
    if (!dot || dot == dash + 1 || (size_t)(dot - dash - 1) > 10 ||
        strcmp(dot, ".bmp") != 0) {
        return false;
    }

    char index_text[11];
    memcpy(index_text, dash + 1, (size_t)(dot - dash - 1));
    index_text[dot - dash - 1] = '\0';
    uint32_t generation = 0;
    uint32_t parsed_index = 0;
    if (!parse_decimal_id(generation_text, &generation) ||
        !parse_decimal_id(index_text, &parsed_index) ||
        generation != pic_file_generation ||
        parsed_index >= pic_file_count) {
        return false;
    }
    *file_index = parsed_index;
    return true;
}

static void release_web_file(web_file_t *web_file) {
    if (!web_file) {
        return;
    }
    if (web_file->file_open) {
        FRESULT result = f_close(&web_file->file);
        if (result != FR_OK) {
            LOG_ERROR("Unable to close custom web file (%d)", result);
        }
    }
    unmount_web_sd_card(web_file->card, web_file->mounted_here);
    free(web_file);
}

int fs_open_custom(struct fs_file *file, const char *name) {
    if (!file || !name) {
        return 0;
    }

    bool palette_file =
        strcmp(name, "/tools/E-PAPER-ACT/N-color.act") == 0;
    size_t file_index = 0;
    if (!palette_file &&
        (!preview_id_from_uri(name, &file_index) ||
         !is_bmp_filename(pic_filenames[file_index]))) {
        return 0;
    }

    web_file_t *web_file = calloc(1, sizeof(*web_file));
    if (!web_file) {
        LOG_ERROR("Unable to allocate a custom web file handle");
        return 0;
    }

    FRESULT result =
        mount_web_sd_card(&web_file->card, &web_file->mounted_here);
    if (result != FR_OK) {
        free(web_file);
        return 0;
    }

    char path[FF_LFN_BUF + 16];
    if (palette_file) {
        snprintf(path, sizeof(path), "0:/tools/E-PAPER-ACT/N-color.act");
    } else {
        int path_length = snprintf(path, sizeof(path), "0:/pic/%s",
                                   pic_filenames[file_index]);
        if (path_length < 0 || (size_t)path_length >= sizeof(path)) {
            release_web_file(web_file);
            return 0;
        }
    }

    result = f_open(&web_file->file, path, FA_READ);
    if (result != FR_OK) {
        LOG_ERROR("Unable to open custom web file %s (%d)", path, result);
        release_web_file(web_file);
        return 0;
    }
    web_file->file_open = true;

    FSIZE_t file_size = f_size(&web_file->file);
    if (palette_file) {
        if (file_size != N_COLOR_ACT_SIZE) {
            LOG_ERROR("N-color.act must be %u bytes, got %lu",
                      (unsigned int)N_COLOR_ACT_SIZE,
                      (unsigned long)file_size);
            release_web_file(web_file);
            return 0;
        }
    } else {
        uint8_t signature[2];
        UINT bytes_read = 0;
        result = f_read(&web_file->file, signature, sizeof(signature),
                        &bytes_read);
        if (result != FR_OK || bytes_read != sizeof(signature) ||
            signature[0] != 'B' || signature[1] != 'M' ||
            file_size < 54 || file_size > INT_MAX ||
            f_lseek(&web_file->file, 0) != FR_OK) {
            LOG_ERROR("The selected file is not a readable BMP preview");
            release_web_file(web_file);
            return 0;
        }
    }

    memset(file, 0, sizeof(*file));
    file->data = NULL;
    file->len = (int)file_size;
    file->index = 0;
    file->flags = FS_FILE_FLAGS_HEADER_PERSISTENT;
    file->pextension = web_file;
    return 1;
}

void fs_close_custom(struct fs_file *file) {
    if (file && file->pextension) {
        web_file_t *web_file = file->pextension;
        file->pextension = NULL;
        release_web_file(web_file);
    }
}

int fs_read_custom(struct fs_file *file, char *buffer, int count) {
    if (!file || !file->pextension || !buffer || count <= 0 ||
        file->index >= file->len) {
        return FS_READ_EOF;
    }

    web_file_t *web_file = file->pextension;
    UINT bytes_read = 0;
    FRESULT result =
        f_read(&web_file->file, buffer, (UINT)count, &bytes_read);
    if (result != FR_OK) {
        LOG_ERROR("Unable to read custom web file (%d)", result);
        return FS_READ_EOF;
    }
    if (bytes_read == 0) {
        LOG_ERROR("Custom web file ended before its expected size");
        return FS_READ_EOF;
    }

    file->index += (int)bytes_read;
    return (int)bytes_read;
}

static bool header_name_matches(const char *header, size_t header_length,
                                const char *name) {
    size_t name_length = strlen(name);
    if (header_length < name_length) {
        return false;
    }
    for (size_t i = 0; i < name_length; ++i) {
        char actual = header[i];
        char expected = name[i];
        if (actual >= 'A' && actual <= 'Z') {
            actual = (char)(actual + ('a' - 'A'));
        }
        if (expected >= 'A' && expected <= 'Z') {
            expected = (char)(expected + ('a' - 'A'));
        }
        if (actual != expected) {
            return false;
        }
    }
    return true;
}

static bool is_supported_raw_image_filename(const char *filename) {
    static const char *extensions[] = {
        "bmp", "jpg", "jpeg", "png", "webp", "gif", "avif"};
    for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); ++i) {
        if (filename_has_extension(filename, extensions[i])) {
            return true;
        }
    }
    return false;
}

static bool upload_image_filename_is_valid(const char *filename, bool raw) {
    size_t length = strlen(filename);
    if (length == 0 || length > MAX_UPLOAD_FILENAME_LENGTH ||
        filename[0] == '.' || strcmp(filename, ".") == 0 ||
        strcmp(filename, "..") == 0) {
        return false;
    }

    bool has_extension = false;
    for (size_t i = 0; i < length; ++i) {
        char character = filename[i];
        if (character == '.') {
            has_extension = i > 0 && i + 1 < length;
            continue;
        }
        if (!((character >= 'a' && character <= 'z') ||
              (character >= 'A' && character <= 'Z') ||
              (character >= '0' && character <= '9') ||
              character == '_' || character == '-')) {
            return false;
        }
    }
    return has_extension &&
           (raw ? is_supported_raw_image_filename(filename)
                : is_bmp_filename(filename));
}

static bool extract_upload_filename(const char *request, size_t request_length,
                                   char *filename, size_t filename_capacity,
                                   bool raw) {
    static const char header_name[] = "X-Filename:";
    bool found_filename = false;
    size_t offset = 0;

    while (offset < request_length) {
        size_t line_start = offset;
        while (offset < request_length && request[offset] != '\n') {
            ++offset;
        }
        size_t line_end = offset;
        if (offset < request_length) {
            ++offset;
        }
        if (line_end > line_start && request[line_end - 1] == '\r') {
            --line_end;
        }
        size_t line_length = line_end - line_start;
        if (!header_name_matches(request + line_start, line_length,
                                 header_name)) {
            continue;
        }
        if (found_filename) {
            return false;
        }
        found_filename = true;

        size_t value_start = line_start + sizeof(header_name) - 1;
        while (value_start < line_end &&
               (request[value_start] == ' ' || request[value_start] == '\t')) {
            ++value_start;
        }
        size_t value_length = line_end - value_start;
        while (value_length > 0 &&
               (request[value_start + value_length - 1] == ' ' ||
                request[value_start + value_length - 1] == '\t')) {
            --value_length;
        }
        if (value_length == 0 || value_length >= filename_capacity) {
            return false;
        }
        memcpy(filename, request + value_start, value_length);
        filename[value_length] = '\0';
    }

    return found_filename && upload_image_filename_is_valid(filename, raw);
}

static void set_upload_result(const char *message) {
    snprintf(upload_result, sizeof(upload_result), "%s", message);
}

static void set_upload_filename_result(const char *prefix,
                                       const char *filename) {
    snprintf(upload_result, sizeof(upload_result), "%s%s", prefix, filename);
}

static bool create_upload_file(const char *filename) {
    const char *directory = image_upload.raw ? "pic_raw" : "pic";
    if (image_upload.raw) {
        FRESULT result = f_mkdir("0:/pic_raw");
        if (result != FR_OK && result != FR_EXIST) {
            LOG_ERROR("Unable to create /pic_raw on the SD card (%d)", result);
            set_upload_result("Unable to create /pic_raw on the SD card.");
            return false;
        }
    }

    const char *extension = strrchr(filename, '.');
    size_t stem_length = extension ? (size_t)(extension - filename)
                                   : strlen(filename);

    for (unsigned int suffix = 0; suffix < 1000; ++suffix) {
        char candidate[MAX_UPLOAD_FILENAME_LENGTH + 16];
        int candidate_length;
        if (suffix == 0) {
            candidate_length = snprintf(candidate, sizeof(candidate), "%s",
                                        filename);
        } else {
            candidate_length = snprintf(candidate, sizeof(candidate), "%.*s_%u%s",
                                        (int)stem_length, filename, suffix,
                                        extension ? extension : "");
        }
        if (candidate_length < 0 ||
            (size_t)candidate_length >= sizeof(candidate)) {
            set_upload_result("The image filename is too long.");
            return false;
        }

        int path_length = snprintf(image_upload.path,
                                   sizeof(image_upload.path), "0:/%s/%s",
                                   directory, candidate);
        if (path_length < 0 ||
            (size_t)path_length >= sizeof(image_upload.path)) {
            set_upload_result("The image filename is too long.");
            return false;
        }

        FRESULT result = f_open(&image_upload.file, image_upload.path,
                                FA_CREATE_NEW | FA_WRITE);
        if (result == FR_OK) {
            image_upload.file_open = true;
            set_upload_filename_result("Receiving ", candidate);
            return true;
        }
        if (result != FR_EXIST) {
            LOG_ERROR("Unable to create uploaded image (%d)", result);
            set_upload_result("Unable to create the upload on the SD card.");
            return false;
        }
    }

    set_upload_result("Unable to find an unused filename on the SD card.");
    return false;
}

static void close_upload_storage(bool remove_partial_file) {
    if (image_upload.file_open) {
        FRESULT result = f_close(&image_upload.file);
        if (result != FR_OK) {
            LOG_ERROR("Unable to close uploaded image (%d)", result);
            image_upload.failed = true;
        }
        image_upload.file_open = false;
    }

    if (remove_partial_file && image_upload.path[0] != '\0') {
        FRESULT result = f_unlink(image_upload.path);
        if (result != FR_OK && result != FR_NO_FILE) {
            LOG_ERROR("Unable to remove incomplete uploaded image (%d)",
                      result);
        }
    }

    if (!unmount_web_sd_card(image_upload.card, image_upload.mounted_here)) {
        image_upload.failed = true;
        image_upload.mounted_here = false;
    }
}

err_t httpd_post_begin(void *connection, const char *uri,
                       const char *http_request, u16_t http_request_length,
                       int content_length, char *response_uri,
                       u16_t response_uri_length, u8_t *post_auto_window) {
    bool raw = strcmp(uri, "/upload_raw.cgi") == 0;
    if (!raw && strcmp(uri, "/upload.cgi") != 0) {
        return ERR_VAL;
    }

    set_upload_result("Upload rejected.");
    if (image_upload.active || content_length <= 0 ||
        (uint32_t)content_length >
            (raw ? MAX_RAW_UPLOAD_SIZE : MAX_IMAGE_UPLOAD_SIZE)) {
        set_upload_result(raw
                              ? "Choose an original image no larger than 25 MiB."
                              : "Choose a converted BMP no larger than 5 MiB.");
        snprintf(response_uri, response_uri_length, "/upload.shtml");
        return ERR_VAL;
    }

    char filename[MAX_UPLOAD_FILENAME_LENGTH + 1];
    if (!extract_upload_filename(http_request, http_request_length, filename,
                                 sizeof(filename), raw)) {
        set_upload_result(
            raw ? "Choose an original image with a supported extension and simple filename."
                : "Choose a BMP with a simple filename (letters, numbers, '.', '_' or '-').");
        snprintf(response_uri, response_uri_length, "/upload.shtml");
        return ERR_VAL;
    }

    memset(&image_upload, 0, sizeof(image_upload));
    image_upload.connection = connection;
    image_upload.expected_size = (uint32_t)content_length;
    image_upload.raw = raw;
    FRESULT mount_result =
        mount_web_sd_card(&image_upload.card, &image_upload.mounted_here);
    if (mount_result != FR_OK) {
        set_upload_result("Unable to access the SD card.");
        snprintf(response_uri, response_uri_length, "/upload.shtml");
        return ERR_VAL;
    }

    if (!create_upload_file(filename)) {
        close_upload_storage(false);
        snprintf(response_uri, response_uri_length, "/upload.shtml");
        return ERR_VAL;
    }

    image_upload.active = true;
    *post_auto_window = 1;
    return ERR_OK;
}

err_t httpd_post_receive_data(void *connection, struct pbuf *p) {
    err_t result = ERR_OK;
    if (!p) {
        return ERR_ARG;
    }

    if (!image_upload.active || image_upload.connection != connection) {
        result = ERR_VAL;
    } else {
        for (struct pbuf *segment = p; segment; segment = segment->next) {
            uint32_t segment_length = segment->len;
            if (image_upload.received_size > image_upload.expected_size ||
                segment_length > image_upload.expected_size -
                                     image_upload.received_size) {
                image_upload.failed = true;
                image_upload.received_size = image_upload.expected_size + 1;
                continue;
            }

            if (!image_upload.failed && segment_length > 0) {
                UINT bytes_written = 0;
                FRESULT write_result =
                    f_write(&image_upload.file, segment->payload,
                            (UINT)segment_length, &bytes_written);
                if (write_result != FR_OK ||
                    bytes_written != segment_length) {
                    LOG_ERROR("Failed to write uploaded image (%d), wrote %u of %u bytes",
                              write_result, (unsigned int)bytes_written,
                              (unsigned int)segment_length);
                    image_upload.failed = true;
                }
            }
            if (image_upload.received_size <= image_upload.expected_size) {
                image_upload.received_size += segment_length;
            }
        }
    }

    pbuf_free(p);
    return result;
}

static void finish_image_upload(void) {
    bool success = image_upload.active && !image_upload.failed &&
                   image_upload.received_size == image_upload.expected_size;
    char filename[UPLOAD_PATH_CAPACITY] = {0};
    if (success) {
        const char *stored_name = strrchr(image_upload.path, '/');
        if (stored_name) {
            snprintf(filename, sizeof(filename), "%s", stored_name + 1);
        }
        FRESULT result = f_sync(&image_upload.file);
        if (result != FR_OK) {
            LOG_ERROR("Unable to sync uploaded image (%d)", result);
            image_upload.failed = true;
            success = false;
        }
    } else if (image_upload.active) {
        image_upload.failed = true;
    }

    close_upload_storage(!success);
    if (image_upload.failed) {
        success = false;
    }
    if (success) {
        const char *directory =
            image_upload.raw ? "/pic_raw" : "/pic";
        set_upload_filename_result(
            image_upload.raw ? "Saved to /pic_raw: " : "Saved to /pic: ",
            filename);
        LOG_INFO("Saved uploaded image to %s: %s", directory, filename);
    } else if (image_upload.active) {
        set_upload_result("Image upload failed. Check the SD card before retrying.");
    }

    image_upload.active = false;
    image_upload.connection = NULL;
}

void httpd_post_finished(void *connection, char *response_uri,
                         u16_t response_uri_length) {
    if (image_upload.active && image_upload.connection == connection) {
        finish_image_upload();
        snprintf(response_uri, response_uri_length, "/upload.shtml");
    }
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
                                  size_t password_capacity,
                                  wifi_ap_scan_ready_callback on_ap_ready) {
    if (!selected_ssid || !selected_password || ssid_capacity == 0 ||
        password_capacity == 0 || !on_ap_ready) {
        LOG_ERROR("Wi-Fi setup requires credential output buffers and an AP-ready callback");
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

    char ap_ip[IP4ADDR_STRLEN_MAX];
    ip4addr_ntoa_r(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_AP]),
                   ap_ip, sizeof(ap_ip));
    snprintf(ap_ssid, sizeof(ap_ssid), "%s", AP_SSID);
    on_ap_ready(AP_SSID, AP_PASSWORD, ap_ip);
    LOG_INFO("Connect and open http://%s/ within 20 seconds", ap_ip);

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
