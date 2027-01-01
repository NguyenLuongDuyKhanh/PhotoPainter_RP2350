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
#ifndef LWIP_MDNS_RESPONDER
#define LWIP_MDNS_RESPONDER 1
#endif
#include "lwip/apps/mdns.h"
#include "lwip/dns.h"
#include "lwip/ip4_addr.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"

#include "dhcpserver.h"
#include "dnsserver.h"
#include "ff.h"
#include "hw_config.h"
#include "log.h"
#include "Configuration/configuration_manager.h"
#include "wifi_ap_scan.h"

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
#define THUMBNAIL_PATH_CAPACITY (FF_LFN_BUF + 32)
#define THUMBNAIL_MAX_WIDTH 120u
#define THUMBNAIL_MAX_HEIGHT 72u
#define BMP_HEADER_SIZE 54u
#define BMP_SOURCE_ROW_BUFFER_SIZE (800u * 3u)
#define BMP_THUMBNAIL_ROW_BUFFER_SIZE (THUMBNAIL_MAX_WIDTH * 3u + 3u)

typedef enum {
    CONNECTION_STATUS_IDLE,
    CONNECTION_STATUS_CONNECTING,
    CONNECTION_STATUS_FAILED
} connection_status_t;

typedef enum {
    JOIN_STATUS_IDLE,
    JOIN_STATUS_CONNECTING,
    JOIN_STATUS_WRONG_PASSWORD,
    JOIN_STATUS_NO_INTERNET,
    JOIN_STATUS_CONNECTED,
    JOIN_STATUS_ERROR
} join_status_t;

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
static char hidden_file_list_html[FILE_LIST_HTML_CAPACITY];
static size_t hidden_file_list_html_length;
static char pic_filenames[MAX_PIC_FILES][FF_LFN_BUF + 1];
static char hidden_filenames[MAX_PIC_FILES][FF_LFN_BUF + 1];
static size_t pic_file_count;
static size_t hidden_file_count;
static uint8_t thumbnail_source_row[BMP_SOURCE_ROW_BUFFER_SIZE];
static uint8_t thumbnail_output_row[BMP_THUMBNAIL_ROW_BUFFER_SIZE];
static unsigned int omitted_pic_file_count;
static unsigned int omitted_hidden_file_count;
static uint32_t pic_file_generation;
static bool scan_started;
static bool connect_requested;
static bool requested_update;
static size_t requested_credential_index;
static volatile connection_status_t connection_status;
static absolute_time_t next_scan_time;
static image_upload_t image_upload;
static char upload_result[128] = "Choose an image to convert and upload.";
static char file_action_result[128] = "Manage images for the gallery.";
static char ap_ssid[33] = AP_SSID;
static char ap_ip[IP4ADDR_STRLEN_MAX] = "192.168.4.1";

static bool join_requested;
static char join_ssid[33];
static char join_password[65];
static volatile join_status_t join_status;
static char join_status_message[256];
static bool forget_requested;
static char forget_ssid[33];
static volatile bool ap_should_stop;

static bool settings_save_requested;
static uint32_t settings_sleep_interval_s;
static bool settings_dashboard_enabled;
static uint32_t settings_dashboard_images_per_display;

static const char *ssi_tags[] = {
    "networks", "connection", "upload_result", "ap_ssid", "ap_ip", "files",
    "action", "wifi_status", "sleep_secs", "firmware_version", "hidden",
    "dashboard_enabled", "dashboard_images_per_display"};

static const char *connect_cgi_handler(int index, int parameter_count,
                                       char *parameter_names[],
                                       char *parameter_values[]);
static const char *join_cgi_handler(int index, int parameter_count,
                                    char *parameter_names[],
                                    char *parameter_values[]);
static const char *forget_cgi_handler(int index, int parameter_count,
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
static const char *hide_image_cgi_handler(int index, int parameter_count,
                                           char *parameter_names[],
                                           char *parameter_values[]);
static const char *show_image_cgi_handler(int index, int parameter_count,
                                          char *parameter_names[],
                                          char *parameter_values[]);
static const char *settings_cgi_handler(int index, int parameter_count,
                                        char *parameter_names[],
                                        char *parameter_values[]);
static bool extract_upload_filename(const char *request, size_t request_length,
                                   char *filename, size_t filename_capacity,
                                   bool raw);
static bool upload_image_filename_is_valid(const char *filename, bool raw);
static bool is_bmp_filename(const char *filename);
static bool build_thumbnail_path(const char *filename, char *path,
                                 size_t path_capacity);
static bool generate_image_thumbnail(const char *filename);
static void set_upload_result(const char *message);
static void finish_image_upload(void);
static bool build_image_file_lists(void);

static tCGI cgi_handlers[] = {
    {"/connect.cgi", connect_cgi_handler},
    {"/join.cgi", join_cgi_handler},
    {"/forget.cgi", forget_cgi_handler},
    {"/wifi", wifi_page_cgi_handler},
    {"/images", images_page_cgi_handler},
    {"/delete_image.cgi", delete_image_cgi_handler},
    {"/hide_image.cgi", hide_image_cgi_handler},
    {"/show_image.cgi", show_image_cgi_handler},
    {"/settings.cgi", settings_cgi_handler}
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

/* Percent-decode a CGI parameter value in-place.  '+' is treated as space.
   Returns the new length. */
static size_t url_decode(char *s)
{
    char *read = s, *write = s;
    while (*read) {
        if (*read == '+') {
            *write++ = ' ';
            ++read;
        } else if (*read == '%' && read[1] && read[2]) {
            char hi = read[1], lo = read[2];
            if (hi >= '0' && hi <= '9') hi = (char)(hi - '0');
            else if (hi >= 'A' && hi <= 'F') hi = (char)(hi - 'A' + 10);
            else if (hi >= 'a' && hi <= 'f') hi = (char)(hi - 'a' + 10);
            else { *write++ = *read++; continue; }
            if (lo >= '0' && lo <= '9') lo = (char)(lo - '0');
            else if (lo >= 'A' && lo <= 'F') lo = (char)(lo - 'A' + 10);
            else if (lo >= 'a' && lo <= 'f') lo = (char)(lo - 'a' + 10);
            else { *write++ = *read++; continue; }
            *write++ = (char)((hi << 4) | lo);
            read += 3;
        } else {
            *write++ = *read++;
        }
    }
    *write = '\0';
    return (size_t)(write - s);
}

/* Signal strength (RSSI dBm) → 0–4 bars. */
static int rssi_to_bars(int16_t rssi)
{
    if (rssi >= -55) return 4;
    if (rssi >= -65) return 3;
    if (rssi >= -75) return 2;
    if (rssi >= -85) return 1;
    return 0;
}

/* Append an inline SVG Wi-Fi icon (4-arc style, bars 0–4 filled). */
static void append_signal_icon(int bars)
{
    /*
     * Four concentric arcs: outermost = bar 4, innermost = bar 1.
     * Filled arcs are --text colour; empty arcs are --line colour.
     * A circle dot at the bottom is always filled when bars >= 1.
     */
    append_text(pending_results, sizeof(pending_results),
                &pending_results_length,
                "<svg class=\"signal-icon\" viewBox=\"0 0 20 20\" fill=\"none\" "
                "stroke-linecap=\"round\" aria-hidden=\"true\">"
                /* arc 4 (outermost) */
                "<path stroke=\"%s\" d=\"M2.5 8.5a11 11 0 0 1 15 0\"/>",
                bars >= 4 ? "currentColor" : "var(--line)");
    /* arc 3 */
    append_text(pending_results, sizeof(pending_results),
                &pending_results_length,
                "<path stroke=\"%s\" d=\"M5 11a7.5 7.5 0 0 1 10 0\"/>",
                bars >= 3 ? "currentColor" : "var(--line)");
    /* arc 2 */
    append_text(pending_results, sizeof(pending_results),
                &pending_results_length,
                "<path stroke=\"%s\" d=\"M7.5 13.5a4 4 0 0 1 5 0\"/>",
                bars >= 2 ? "currentColor" : "var(--line)");
    /* arc 1 (innermost) */
    append_text(pending_results, sizeof(pending_results),
                &pending_results_length,
                "<path stroke=\"%s\" d=\"M9.5 16a1.5 1.5 0 0 1 1 0\"/>",
                bars >= 1 ? "currentColor" : "var(--line)");
    append_text(pending_results, sizeof(pending_results),
                &pending_results_length,
                "</svg>");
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

static bool build_thumbnail_path(const char *filename, char *path,
                                 size_t path_capacity) {
    if (!filename || !path || !is_bmp_filename(filename)) {
        return false;
    }

    const char *extension = strrchr(filename, '.');
    size_t stem_length = (size_t)(extension - filename);
    if (stem_length + sizeof(".THUMBNAILS") - 1 > FF_MAX_LFN) {
        return false;
    }
    int path_length = snprintf(path, path_capacity,
                               "0:/thumbnails/%.*s.THUMBNAILS",
                               (int)stem_length, filename);
    return path_length >= 0 && (size_t)path_length < path_capacity;
}

static uint16_t read_u16_le(const uint8_t *bytes) {
    return (uint16_t)bytes[0] | (uint16_t)((uint16_t)bytes[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void write_u16_le(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void write_u32_le(uint8_t *bytes, uint32_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static bool generate_image_thumbnail(const char *filename) {
    char source_path[UPLOAD_PATH_CAPACITY];
    int source_path_length =
        snprintf(source_path, sizeof(source_path), "0:/pic/%s", filename);
    char thumbnail_path[THUMBNAIL_PATH_CAPACITY];
    if (source_path_length < 0 ||
        (size_t)source_path_length >= sizeof(source_path) ||
        !build_thumbnail_path(filename, thumbnail_path,
                              sizeof(thumbnail_path))) {
        LOG_ERROR("Unable to build thumbnail paths for %s", filename);
        return false;
    }

    FRESULT result = f_mkdir("0:/thumbnails");
    if (result == FR_EXIST) {
        FILINFO directory_info = {0};
        result = f_stat("0:/thumbnails", &directory_info);
        if (result == FR_OK && !(directory_info.fattrib & AM_DIR)) {
            result = FR_INVALID_NAME;
        }
    }
    if (result != FR_OK) {
        LOG_ERROR("Unable to create the thumbnail folder (%d)", result);
        return false;
    }

    FIL source_file = {0};
    FIL thumbnail_file = {0};
    bool source_open = false;
    bool thumbnail_open = false;
    bool thumbnail_created = false;
    bool success = false;
    uint8_t source_header[BMP_HEADER_SIZE];
    uint8_t thumbnail_header[BMP_HEADER_SIZE] = {0};
    UINT bytes_read = 0;
    UINT bytes_written = 0;

    result = f_open(&source_file, source_path, FA_READ);
    if (result != FR_OK) {
        LOG_ERROR("Unable to open BMP for thumbnail generation (%d)", result);
        goto cleanup;
    }
    source_open = true;

    FSIZE_t source_size = f_size(&source_file);
    result = f_read(&source_file, source_header, sizeof(source_header),
                    &bytes_read);
    if (result != FR_OK || bytes_read != sizeof(source_header)) {
        LOG_ERROR("Unable to read BMP header for thumbnail generation (%d)",
                  result);
        goto cleanup;
    }

    uint32_t source_width = read_u32_le(&source_header[18]);
    uint32_t source_height = read_u32_le(&source_header[22]);
    bool dimensions_supported =
        (source_width == 800 && source_height == 480) ||
        (source_width == 480 && source_height == 800);
    uint32_t source_row_stride = (source_width * 3u + 3u) & ~3u;
    uint32_t expected_source_size =
        BMP_HEADER_SIZE + source_row_stride * source_height;
    if (source_header[0] != 'B' || source_header[1] != 'M' ||
        read_u32_le(&source_header[2]) != source_size ||
        read_u32_le(&source_header[10]) != BMP_HEADER_SIZE ||
        read_u32_le(&source_header[14]) != 40 ||
        !dimensions_supported || read_u16_le(&source_header[26]) != 1 ||
        read_u16_le(&source_header[28]) != 24 ||
        read_u32_le(&source_header[30]) != 0 ||
        read_u32_le(&source_header[34]) !=
            source_row_stride * source_height ||
        source_size != expected_source_size) {
        LOG_ERROR("Uploaded BMP is not valid for thumbnail generation");
        goto cleanup;
    }

    uint32_t thumbnail_width = source_width > source_height
                                   ? THUMBNAIL_MAX_WIDTH
                                   : (source_width * THUMBNAIL_MAX_HEIGHT +
                                      source_height / 2) /
                                         source_height;
    uint32_t thumbnail_height = THUMBNAIL_MAX_HEIGHT;
    uint32_t thumbnail_row_stride = (thumbnail_width * 3u + 3u) & ~3u;
    uint32_t thumbnail_data_size =
        thumbnail_row_stride * thumbnail_height;
    uint32_t thumbnail_file_size = BMP_HEADER_SIZE + thumbnail_data_size;

    thumbnail_header[0] = 'B';
    thumbnail_header[1] = 'M';
    write_u32_le(&thumbnail_header[2], thumbnail_file_size);
    write_u32_le(&thumbnail_header[10], BMP_HEADER_SIZE);
    write_u32_le(&thumbnail_header[14], 40);
    write_u32_le(&thumbnail_header[18], thumbnail_width);
    write_u32_le(&thumbnail_header[22], thumbnail_height);
    write_u16_le(&thumbnail_header[26], 1);
    write_u16_le(&thumbnail_header[28], 24);
    write_u32_le(&thumbnail_header[34], thumbnail_data_size);
    write_u32_le(&thumbnail_header[38], 2835);
    write_u32_le(&thumbnail_header[42], 2835);

    result = f_open(&thumbnail_file, thumbnail_path,
                    FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK) {
        LOG_ERROR("Unable to create image thumbnail (%d)", result);
        goto cleanup;
    }
    thumbnail_open = true;
    thumbnail_created = true;

    result = f_write(&thumbnail_file, thumbnail_header,
                     sizeof(thumbnail_header), &bytes_written);
    if (result != FR_OK || bytes_written != sizeof(thumbnail_header)) {
        LOG_ERROR("Unable to write thumbnail BMP header (%d)", result);
        goto cleanup;
    }

    for (uint32_t row = 0; row < thumbnail_height; ++row) {
        uint32_t source_row = row * source_height / thumbnail_height;
        FSIZE_t source_offset =
            BMP_HEADER_SIZE + source_row * source_row_stride;
        result = f_lseek(&source_file, source_offset);
        if (result != FR_OK) {
            LOG_ERROR("Unable to seek source BMP row for thumbnail (%d)",
                      result);
            goto cleanup;
        }
        result = f_read(&source_file, thumbnail_source_row,
                        source_row_stride, &bytes_read);
        if (result != FR_OK || bytes_read != source_row_stride) {
            LOG_ERROR("Unable to read source BMP row for thumbnail (%d)",
                      result);
            goto cleanup;
        }

        memset(thumbnail_output_row, 0, thumbnail_row_stride);
        for (uint32_t column = 0; column < thumbnail_width; ++column) {
            uint32_t source_column = column * source_width / thumbnail_width;
            memcpy(&thumbnail_output_row[column * 3u],
                   &thumbnail_source_row[source_column * 3u], 3);
        }
        result = f_write(&thumbnail_file, thumbnail_output_row,
                         thumbnail_row_stride, &bytes_written);
        if (result != FR_OK || bytes_written != thumbnail_row_stride) {
            LOG_ERROR("Unable to write thumbnail BMP row (%d)", result);
            goto cleanup;
        }
    }

    result = f_sync(&thumbnail_file);
    if (result != FR_OK) {
        LOG_ERROR("Unable to sync image thumbnail (%d)", result);
        goto cleanup;
    }
    success = true;

cleanup:
    if (thumbnail_open) {
        FRESULT close_result = f_close(&thumbnail_file);
        if (close_result != FR_OK) {
            LOG_ERROR("Unable to close image thumbnail (%d)", close_result);
            success = false;
        }
    }
    if (source_open) {
        FRESULT close_result = f_close(&source_file);
        if (close_result != FR_OK) {
            LOG_ERROR("Unable to close source BMP after thumbnailing (%d)",
                      close_result);
            success = false;
        }
    }
    if (!success && thumbnail_created) {
        FRESULT unlink_result = f_unlink(thumbnail_path);
        if (unlink_result != FR_OK && unlink_result != FR_NO_FILE) {
            LOG_ERROR("Unable to remove incomplete thumbnail (%d)",
                      unlink_result);
        }
    }
    if (success) {
        LOG_INFO("Created image thumbnail: %s", thumbnail_path);
    }
    return success;
}

static bool append_image_directory_listing(
    const char *directory_path, const char *directory_label, bool hidden,
    bool allow_missing, char *html, size_t html_capacity, size_t *html_length,
    char filenames[MAX_PIC_FILES][FF_LFN_BUF + 1], size_t *file_count,
    unsigned int *omitted_file_count) {
    DIR directory = {0};
    FRESULT result = f_opendir(&directory, directory_path);
    if (allow_missing && (result == FR_NO_PATH || result == FR_NO_FILE)) {
        append_text(html, html_capacity, html_length,
                    "<li class=\"empty\">No hidden images.</li>");
        return true;
    }
    if (result != FR_OK) {
        LOG_ERROR("Unable to open the %s folder (%d)", directory_label,
                  result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Unable to open the %s folder.", directory_label);
        append_text(html, html_capacity, html_length,
                    "<li class=\"empty\">Unable to open %s.</li>",
                    directory_label);
        return false;
    }

    FILINFO info = {0};
    while ((result = f_readdir(&directory, &info)) == FR_OK &&
           info.fname[0] != '\0') {
        if (info.fattrib & AM_DIR) {
            continue;
        }
        if (!pic_filename_is_safe(info.fname) ||
            *file_count >= MAX_PIC_FILES ||
            *html_length + 96 >= html_capacity) {
            ++*omitted_file_count;
            continue;
        }

        size_t file_index = *file_count;
        size_t item_start = *html_length;
        snprintf(filenames[file_index], FF_LFN_BUF + 1, "%s", info.fname);
        append_text(html, html_capacity, html_length,
                    "<li class=\"file-item\"><div class=\"file-meta\">"
                    "<strong class=\"file-name\">");
        append_escaped_html(html, html_capacity, html_length,
                            filenames[file_index]);
        append_text(html, html_capacity, html_length,
                    "</strong><span class=\"file-size\">%llu bytes</span>"
                    "</div><div class=\"file-actions\">",
                    (unsigned long long)info.fsize);

        if (is_bmp_filename(filenames[file_index])) {
            char thumbnail_path[THUMBNAIL_PATH_CAPACITY];
            if (build_thumbnail_path(filenames[file_index], thumbnail_path,
                                     sizeof(thumbnail_path))) {
                FILINFO thumbnail_info = {0};
                FRESULT thumbnail_result =
                    f_stat(thumbnail_path, &thumbnail_info);
                if (thumbnail_result == FR_OK &&
                    !(thumbnail_info.fattrib & AM_DIR)) {
                    append_text(html, html_capacity, html_length,
                                "<img class=\"image-thumbnail\" "
                                "src=\"%s/%lu-%u.bmp\" alt=\"\" "
                                "loading=\"lazy\">",
                                hidden ? "/thumbnail_hidden" : "/thumbnail",
                                (unsigned long)pic_file_generation,
                                (unsigned int)file_index);
                } else if (thumbnail_result != FR_NO_FILE &&
                           thumbnail_result != FR_NO_PATH) {
                    LOG_ERROR("Unable to find cached thumbnail %s (%d)",
                              thumbnail_path, thumbnail_result);
                }
            }
        }

        if (!hidden && is_bmp_filename(filenames[file_index])) {
            append_text(html, html_capacity, html_length,
                        "<button class=\"preview-button\" type=\"button\" "
                        "data-preview-id=\"%u\" data-preview-generation=\"%lu\">"
                        "Preview</button>",
                        (unsigned int)file_index,
                        (unsigned long)pic_file_generation);
        } else if (!hidden) {
            append_text(html, html_capacity, html_length,
                        "<span class=\"file-unavailable\">BMP preview only</span>");
        }

        append_text(html, html_capacity, html_length,
                    "<form class=\"move-image-form\" action=\"%s\" "
                    "method=\"get\"><input type=\"hidden\" name=\"id\" "
                    "value=\"%u\"><input type=\"hidden\" name=\"generation\" "
                    "value=\"%lu\"><button type=\"submit\">%s</button></form>",
                    hidden ? "/show_image.cgi" : "/hide_image.cgi",
                    (unsigned int)file_index,
                    (unsigned long)pic_file_generation,
                    hidden ? "Show" : "Hide");

        if (!hidden) {
            append_text(html, html_capacity, html_length,
                        "<form class=\"delete-form\" action=\"/delete_image.cgi\" "
                        "method=\"get\"><input type=\"hidden\" name=\"id\" "
                        "value=\"%u\"><input type=\"hidden\" name=\"generation\" "
                        "value=\"%lu\"><button class=\"delete-button\" "
                        "type=\"submit\">Remove</button></form>",
                        (unsigned int)file_index,
                        (unsigned long)pic_file_generation);
        }
        append_text(html, html_capacity, html_length, "</div></li>");

        if (*html_length >= html_capacity - 1 ||
            *html_length + 96 >= html_capacity) {
            *html_length = item_start;
            html[*html_length] = '\0';
            ++*omitted_file_count;
            continue;
        }
        ++*file_count;
    }

    FRESULT close_result = f_closedir(&directory);
    if (result != FR_OK) {
        LOG_ERROR("Unable to read the %s folder (%d)", directory_label,
                  result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Unable to finish reading the %s folder.", directory_label);
        append_text(html, html_capacity, html_length,
                    "<li class=\"empty\">Unable to finish reading %s.</li>",
                    directory_label);
    }
    if (close_result != FR_OK) {
        LOG_ERROR("Unable to close the %s folder (%d)", directory_label,
                  close_result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Unable to close the %s folder.", directory_label);
    }
    if (*file_count == 0 && *omitted_file_count == 0 &&
        result == FR_OK) {
        append_text(html, html_capacity, html_length,
                    "<li class=\"empty\">No files found in %s.</li>",
                    directory_label);
    }
    if (*omitted_file_count > 0) {
        append_text(html, html_capacity, html_length,
                    "<li class=\"note\">%u additional file(s) omitted.</li>",
                    *omitted_file_count);
    }
    return result == FR_OK && close_result == FR_OK;
}

static bool build_image_file_lists(void) {
    file_list_html_length = 0;
    file_list_html[0] = '\0';
    hidden_file_list_html_length = 0;
    hidden_file_list_html[0] = '\0';
    pic_file_count = 0;
    hidden_file_count = 0;
    omitted_pic_file_count = 0;
    omitted_hidden_file_count = 0;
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
        append_text(hidden_file_list_html, sizeof(hidden_file_list_html),
                    &hidden_file_list_html_length,
                    "<li class=\"empty\">The SD card is unavailable.</li>");
        return false;
    }

    bool pic_ok = append_image_directory_listing(
        "0:/pic", "/pic", false, false, file_list_html,
        sizeof(file_list_html), &file_list_html_length, pic_filenames,
        &pic_file_count, &omitted_pic_file_count);
    bool hidden_ok = append_image_directory_listing(
        "0:/pic_hidden", "/pic_hidden", true, true, hidden_file_list_html,
        sizeof(hidden_file_list_html), &hidden_file_list_html_length,
        hidden_filenames, &hidden_file_count, &omitted_hidden_file_count);
    bool unmounted = unmount_web_sd_card(card, mounted_here);
    if (!unmounted) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "The SD card could not be unmounted after reading image folders.");
    }
    return pic_ok && hidden_ok && unmounted;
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
        int bars = rssi_to_bars(entry->rssi);

        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<li class=\"network\">"
                    "<div class=\"network-heading\">");
        append_signal_icon(bars);
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<strong class=\"ssid\">");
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
        }
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length, "</div>");

        /* Right-side detail + action area */
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<div class=\"network-details\">"
                    "<span>Channel %u</span>"
                    "<span class=\"security\">%s</span>"
                    "</div>",
                    entry->channel,
                    entry->auth_mode == CYW43_AUTH_OPEN ? "Open" : "Secured");

        /* Action buttons */
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "<div class=\"network-actions\">");
        if (is_saved) {
            /* Connect using stored credentials */
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        "<form class=\"connect-form\" action=\"/connect.cgi\" method=\"get\">"
                        "<input type=\"hidden\" name=\"network\" value=\"%u\">"
                        "<button type=\"submit\" name=\"action\" value=\"connect\" "
                        "class=\"btn-connect\">Connect</button>"
                        "<button type=\"submit\" name=\"action\" value=\"update\" "
                        "class=\"btn-connect\">Connect &amp; update</button>"
                        "</form>",
                        (unsigned int)saved_credential_index);
            /* Forget button */
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        "<button class=\"btn-forget\" type=\"button\" "
                        "data-ssid=\"");
            append_escaped_ssid(entry->ssid, entry->ssid_length);
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        "\">Forget</button>");
        } else if (entry->ssid_length > 0) {
            /* Join with password prompt — open inline form via JS */
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        "<button class=\"btn-join\" type=\"button\" "
                        "data-ssid=\"");
            append_escaped_ssid(entry->ssid, entry->ssid_length);
            append_text(pending_results, sizeof(pending_results),
                        &pending_results_length,
                        "\" data-open=\"%s\">Join</button>",
                        entry->auth_mode == CYW43_AUTH_OPEN ? "open" : "secured");
        }
        append_text(pending_results, sizeof(pending_results),
                    &pending_results_length,
                    "</div></li>\n");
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

    if (index == 7) {
        /* JSON: {"status":"idle"|"connecting"|"wrong_password"|"no_internet"|"connected"|"error",
                  "message":"..."} */
        const char *status_str;
        switch (join_status) {
            case JOIN_STATUS_CONNECTING:    status_str = "connecting";     break;
            case JOIN_STATUS_WRONG_PASSWORD:status_str = "wrong_password"; break;
            case JOIN_STATUS_NO_INTERNET:   status_str = "no_internet";    break;
            case JOIN_STATUS_CONNECTED:     status_str = "connected";      break;
            case JOIN_STATUS_ERROR:         status_str = "error";          break;
            default:                        status_str = "idle";           break;
        }
        int written = snprintf(insert, (size_t)insert_length,
                               "{\"status\":\"%s\",\"message\":\"%s\"}",
                               status_str, join_status_message);
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index == 8) {
        /* Current gallery sleep interval in seconds. */
        int written = snprintf(insert, (size_t)insert_length, "%u",
                               (unsigned int)config_get_sleep_interval_s());
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index == 9) {
        int written = snprintf(insert, (size_t)insert_length, "%s",
                               FIRMWARE_VERSION);
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index == 11) {
        int written = snprintf(insert, (size_t)insert_length, "%s",
                               config_get_dashboard_enabled() ? "checked" : "");
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index == 12) {
        int written = snprintf(insert, (size_t)insert_length, "%u",
                               (unsigned int)config_get_dashboard_images_per_display());
        if (written < 0) {
            return 0;
        }
        if (written >= insert_length) {
            return (u16_t)(insert_length - 1);
        }
        return (u16_t)written;
    }

    if (index != 0 && index != 5 && index != 10) {
        return 0;
    }

    const char *results = displayed_results;
    size_t results_length = displayed_results_length;
    if (index == 5) {
        results = file_list_html;
        results_length = file_list_html_length;
    } else if (index == 10) {
        results = hidden_file_list_html;
        results_length = hidden_file_list_html_length;
    }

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
    bool found_action = false;
    bool update = false;
    size_t credential_index = 0;

    for (int i = 0; i < parameter_count; ++i) {
        if (!parameter_names[i]) {
            continue;
        }
        if (strcmp(parameter_names[i], "action") == 0) {
            if (found_action || !parameter_values[i]) {
                valid_network = false;
                break;
            }
            found_action = true;
            if (strcmp(parameter_values[i], "update") == 0) {
                update = true;
            } else if (strcmp(parameter_values[i], "connect") != 0) {
                valid_network = false;
                break;
            }
            continue;
        }
        if (strcmp(parameter_names[i], "network") != 0) {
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
        requested_update = update;
        connect_requested = true;
        connection_status = CONNECTION_STATUS_CONNECTING;
    }
    return "/index.shtml";
}

static const char *join_cgi_handler(int index, int parameter_count,
                                    char *parameter_names[],
                                    char *parameter_values[]) {
    (void)index;

    char ssid[33] = {0};
    char password[65] = {0};
    bool found_ssid = false;
    bool found_password = false;
    bool valid = true;

    for (int i = 0; i < parameter_count && valid; ++i) {
        if (!parameter_names[i]) {
            continue;
        }
        if (strcmp(parameter_names[i], "ssid") == 0) {
            if (found_ssid || parameter_values[i] == NULL) {
                valid = false; break;
            }
            found_ssid = true;
            size_t len = strlen(parameter_values[i]);
            if (len >= sizeof(ssid)) { valid = false; break; }
            memcpy(ssid, parameter_values[i], len + 1);
            url_decode(ssid);
            if (ssid[0] == '\0') { valid = false; break; }
        } else if (strcmp(parameter_names[i], "password") == 0) {
            if (found_password || parameter_values[i] == NULL) {
                valid = false; break;
            }
            found_password = true;
            size_t len = strlen(parameter_values[i]);
            if (len >= sizeof(password)) { valid = false; break; }
            memcpy(password, parameter_values[i], len + 1);
            url_decode(password);
        }
    }

    if (!valid || !found_ssid) {
        join_status = JOIN_STATUS_ERROR;
        snprintf(join_status_message, sizeof(join_status_message),
                 "Invalid request parameters.");
        return "/wifi.shtml";
    }

    /* For open networks (no password), still allow empty password. */
    if (!join_requested) {
        memcpy(join_ssid, ssid, sizeof(join_ssid));
        memcpy(join_password, password, sizeof(join_password));
        join_requested = true;
        join_status = JOIN_STATUS_CONNECTING;
        snprintf(join_status_message, sizeof(join_status_message),
                 "Connecting to %s\u2026", ssid);
    }
    return "/wifi.shtml";
}

static const char *forget_cgi_handler(int index, int parameter_count,
                                      char *parameter_names[],
                                      char *parameter_values[]) {
    (void)index;

    char ssid[33] = {0};
    bool found_ssid = false;
    bool valid = true;

    for (int i = 0; i < parameter_count && valid; ++i) {
        if (!parameter_names[i]) {
            continue;
        }
        if (strcmp(parameter_names[i], "ssid") == 0) {
            if (found_ssid || parameter_values[i] == NULL) {
                valid = false; break;
            }
            found_ssid = true;
            size_t len = strlen(parameter_values[i]);
            if (len >= sizeof(ssid)) { valid = false; break; }
            memcpy(ssid, parameter_values[i], len + 1);
            url_decode(ssid);
            if (ssid[0] == '\0') { valid = false; break; }
        }
    }

    if (!valid || !found_ssid) {
        return "/wifi.shtml";
    }

    if (!forget_requested) {
        memcpy(forget_ssid, ssid, sizeof(forget_ssid));
        forget_requested = true;
    }
    return "/wifi.shtml";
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
             "Manage images to display and images not to display.");
    build_image_file_lists();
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
        build_image_file_lists();
        return "/images.shtml";
    }

    char filename[FF_LFN_BUF + 1];
    snprintf(filename, sizeof(filename), "%s", pic_filenames[id]);
    sd_card_t *card = NULL;
    bool mounted_here = false;
    bool thumbnail_cleanup_failed = false;
    FRESULT result = mount_web_sd_card(&card, &mounted_here);
    if (result == FR_OK && pic_filename_is_safe(filename)) {
        char path[FF_LFN_BUF + 8];
        int path_length = snprintf(path, sizeof(path), "0:/pic/%s", filename);
        if (path_length < 0 || (size_t)path_length >= sizeof(path)) {
            result = FR_INVALID_NAME;
        } else {
            result = f_unlink(path);
            if (result == FR_OK && is_bmp_filename(filename)) {
                char thumbnail_path[THUMBNAIL_PATH_CAPACITY];
                if (!build_thumbnail_path(filename, thumbnail_path,
                                          sizeof(thumbnail_path))) {
                    LOG_ERROR("Unable to build thumbnail path for %s",
                              filename);
                    thumbnail_cleanup_failed = true;
                } else {
                    FRESULT thumbnail_result = f_unlink(thumbnail_path);
                    if (thumbnail_result != FR_OK &&
                        thumbnail_result != FR_NO_FILE) {
                        LOG_ERROR("Unable to remove cached thumbnail (%d)",
                                  thumbnail_result);
                        thumbnail_cleanup_failed = true;
                    }
                }
            }
        }
    } else if (result == FR_OK) {
        result = FR_INVALID_NAME;
    }

    bool unmounted = unmount_web_sd_card(card, mounted_here);
    if (result == FR_OK) {
        snprintf(file_action_result, sizeof(file_action_result),
                 thumbnail_cleanup_failed
                     ? "File removed from /pic, but thumbnail cleanup failed."
                     : "File removed from /pic.");
    } else {
        LOG_ERROR("Unable to remove a file from /pic (%d)", result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Could not remove that file from /pic.");
    }
    if (!unmounted) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "File operation finished, but the SD card could not be unmounted.");
    }
    build_image_file_lists();
    return "/images.shtml";
}

static const char *move_image_cgi_handler(int parameter_count,
                                          char *parameter_names[],
                                          char *parameter_values[],
                                          bool hide) {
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

    size_t file_count = hide ? pic_file_count : hidden_file_count;
    if (!found_id || !found_generation || !valid_parameters ||
        generation != pic_file_generation || id >= file_count) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "That file is no longer available. Reload the page and try again.");
        build_image_file_lists();
        return "/images.shtml";
    }

    char filename[FF_LFN_BUF + 1];
    snprintf(filename, sizeof(filename), "%s",
             hide ? pic_filenames[id] : hidden_filenames[id]);
    sd_card_t *card = NULL;
    bool mounted_here = false;
    FRESULT result = mount_web_sd_card(&card, &mounted_here);
    if (result == FR_OK && pic_filename_is_safe(filename)) {
        char source_path[FF_LFN_BUF + 16];
        char destination_path[FF_LFN_BUF + 16];
        const char *source_directory = hide ? "pic" : "pic_hidden";
        const char *destination_directory = hide ? "pic_hidden" : "pic";
        int source_length =
            snprintf(source_path, sizeof(source_path), "0:/%s/%s",
                     source_directory, filename);
        int destination_length =
            snprintf(destination_path, sizeof(destination_path), "0:/%s/%s",
                     destination_directory, filename);
        if (source_length < 0 ||
            (size_t)source_length >= sizeof(source_path) ||
            destination_length < 0 ||
            (size_t)destination_length >= sizeof(destination_path)) {
            result = FR_INVALID_NAME;
        } else {
            if (hide) {
                result = f_mkdir("0:/pic_hidden");
                if (result == FR_EXIST) {
                    FILINFO directory_info = {0};
                    result = f_stat("0:/pic_hidden", &directory_info);
                    if (result == FR_OK &&
                        !(directory_info.fattrib & AM_DIR)) {
                        result = FR_INVALID_NAME;
                    }
                }
            }
            if (result == FR_OK) {
                result = f_rename(source_path, destination_path);
                if (result == FR_OK) {
                    LOG_INFO("Moved image %s from /%s to /%s", filename,
                             source_directory, destination_directory);
                }
            }
        }
    } else if (result == FR_OK) {
        result = FR_INVALID_NAME;
    }

    bool unmounted = unmount_web_sd_card(card, mounted_here);
    if (result == FR_OK) {
        int index_result = config_save_pic_index(1);
        if (index_result != 0) {
            LOG_ERROR("Image moved, but the gallery index could not be reset");
            snprintf(file_action_result, sizeof(file_action_result),
                     "Image moved, but the gallery index could not be reset.");
        } else {
            snprintf(file_action_result, sizeof(file_action_result),
                     hide ? "Image moved to /pic_hidden."
                          : "Image moved to /pic.");
        }
    } else if (result == FR_EXIST) {
        LOG_ERROR("Unable to move a file because the destination exists (%d)",
                  result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "A file with that name already exists in the destination folder.");
    } else {
        LOG_ERROR("Unable to move a file %s its image folder (%d)",
                  hide ? "from" : "back to", result);
        snprintf(file_action_result, sizeof(file_action_result),
                 "Could not move that file. SD-card error %d.", result);
    }
    if (!unmounted) {
        snprintf(file_action_result, sizeof(file_action_result),
                 "File operation finished, but the SD card could not be unmounted.");
    }
    build_image_file_lists();
    return "/images.shtml";
}

static const char *hide_image_cgi_handler(int index, int parameter_count,
                                          char *parameter_names[],
                                          char *parameter_values[]) {
    (void)index;
    return move_image_cgi_handler(parameter_count, parameter_names,
                                  parameter_values, true);
}

static const char *show_image_cgi_handler(int index, int parameter_count,
                                          char *parameter_names[],
                                          char *parameter_values[]) {
    (void)index;
    return move_image_cgi_handler(parameter_count, parameter_names,
                                  parameter_values, false);
}

static bool indexed_bmp_id_from_uri(const char *uri, const char *prefix,
                                    size_t file_count, size_t *file_index) {
    size_t prefix_length = strlen(prefix);
    if (strncmp(uri, prefix, prefix_length) != 0) {
        return false;
    }

    const char *separator = uri + prefix_length;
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
        parsed_index >= file_count) {
        return false;
    }
    *file_index = parsed_index;
    return true;
}

static bool thumbnail_id_from_uri(const char *uri, size_t *file_index,
                                  bool *hidden) {
    static const char visible_prefix[] = "/thumbnail/";
    static const char hidden_prefix[] = "/thumbnail_hidden/";
    if (indexed_bmp_id_from_uri(uri, visible_prefix, pic_file_count,
                                file_index)) {
        *hidden = false;
        return true;
    }
    if (indexed_bmp_id_from_uri(uri, hidden_prefix, hidden_file_count,
                                file_index)) {
        *hidden = true;
        return true;
    }
    return false;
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
    bool preview_file =
        indexed_bmp_id_from_uri(name, "/preview/", pic_file_count,
                                &file_index);
    bool hidden_thumbnail = false;
    bool thumbnail_file =
        thumbnail_id_from_uri(name, &file_index, &hidden_thumbnail);
    const char *image_filename =
        hidden_thumbnail ? hidden_filenames[file_index]
                         : pic_filenames[file_index];
    if (!palette_file && !preview_file && !thumbnail_file) {
        return 0;
    }
    if ((preview_file || thumbnail_file) &&
        !is_bmp_filename(image_filename)) {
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

    char path[THUMBNAIL_PATH_CAPACITY];
    if (palette_file) {
        snprintf(path, sizeof(path), "0:/tools/E-PAPER-ACT/N-color.act");
    } else if (thumbnail_file) {
        const char *filename =
            hidden_thumbnail ? hidden_filenames[file_index]
                             : pic_filenames[file_index];
        if (!build_thumbnail_path(filename, path, sizeof(path))) {
            release_web_file(web_file);
            return 0;
        }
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
    } else if (preview_file) {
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
    } else {
        uint8_t signature[BMP_HEADER_SIZE];
        UINT bytes_read = 0;
        result = f_read(&web_file->file, signature, sizeof(signature),
                        &bytes_read);
        if (result != FR_OK || bytes_read != sizeof(signature) ||
            signature[0] != 'B' || signature[1] != 'M' ||
            file_size < BMP_HEADER_SIZE ||
            file_size > BMP_HEADER_SIZE +
                            ((THUMBNAIL_MAX_WIDTH * 3u + 3u) & ~3u) *
                                THUMBNAIL_MAX_HEIGHT ||
            f_lseek(&web_file->file, 0) != FR_OK) {
            LOG_ERROR("The selected thumbnail is not a readable BMP");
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

        if (!image_upload.raw) {
            char hidden_path[UPLOAD_PATH_CAPACITY];
            int hidden_path_length =
                snprintf(hidden_path, sizeof(hidden_path),
                         "0:/pic_hidden/%s", candidate);
            if (hidden_path_length < 0 ||
                (size_t)hidden_path_length >= sizeof(hidden_path)) {
                set_upload_result("The image filename is too long.");
                return false;
            }
            FILINFO hidden_info = {0};
            FRESULT hidden_result = f_stat(hidden_path, &hidden_info);
            if (hidden_result == FR_OK) {
                continue;
            }
            if (hidden_result != FR_NO_FILE && hidden_result != FR_NO_PATH) {
                LOG_ERROR("Unable to check hidden image filename (%d)",
                          hidden_result);
                set_upload_result("Unable to check image names on the SD card.");
                return false;
            }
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
    bool thumbnail_failed = false;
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

    if (success) {
        FRESULT result = f_close(&image_upload.file);
        image_upload.file_open = false;
        if (result != FR_OK) {
            LOG_ERROR("Unable to close uploaded image (%d)", result);
            image_upload.failed = true;
            success = false;
        }
    }
    if (success && !image_upload.raw &&
        !generate_image_thumbnail(filename)) {
        thumbnail_failed = true;
        success = false;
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
        set_upload_result(
            thumbnail_failed && !image_upload.failed
                ? "Thumbnail generation failed; the converted BMP was removed."
                : "Image upload failed. Check the SD card before retrying.");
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

/* DNS lookup result callback for internet check. */
static volatile int dns_check_result; /* 0=pending, 1=ok, -1=failed */

static void internet_check_dns_cb(const char *name, const ip_addr_t *addr,
                                   void *arg) {
    (void)name;
    (void)arg;
    dns_check_result = addr ? 1 : -1;
}

static bool check_internet(void) {
    dns_check_result = 0;
    ip_addr_t addr;
    cyw43_arch_lwip_begin();
    err_t err = dns_gethostbyname("connectivity.gstatic.com",
                                  &addr, internet_check_dns_cb, NULL);
    cyw43_arch_lwip_end();

    if (err == ERR_OK) {
        return true; /* already cached */
    }
    if (err != ERR_INPROGRESS) {
        return false;
    }

    /* Wait up to 8 seconds for DNS reply. */
    absolute_time_t deadline = make_timeout_time_ms(8000);
    while (dns_check_result == 0 &&
           absolute_time_diff_us(get_absolute_time(), deadline) > 0) {
        cyw43_arch_poll();
        sleep_ms(50);
    }
    return dns_check_result == 1;
}

/* Register mDNS hostname "photopainter" so other devices can reach the
   web app at http://photopainter.local/ after the AP has been torn down. */
static void start_mdns(void) {
    mdns_resp_init();
    struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
    if (mdns_resp_add_netif(sta, "photopainter") == ERR_OK) {
        mdns_resp_add_service(sta, "PhotoPainter", "_http",
                              DNSSD_PROTO_TCP, 80, NULL, NULL);
        LOG_INFO("mDNS: photopainter.local registered");
    } else {
        LOG_ERROR("mDNS: failed to register photopainter.local");
    }
}

/* Handle a new join request submitted through the web UI.
   Runs in the serve_scan_page poll loop after the CGI handler sets
   join_requested.  Returns true when the connection succeeded (and the AP
   loop should stop), false when it failed but the AP should stay up. */
static bool handle_join_request(char *selected_ssid, size_t ssid_capacity,
                                char *selected_password,
                                size_t password_capacity) {
    char ssid[33];
    char password[65];
    snprintf(ssid, sizeof(ssid), "%s", join_ssid);
    snprintf(password, sizeof(password), "%s", join_password);

    LOG_INFO("Joining Wi-Fi network: %s", ssid);
    cyw43_arch_enable_sta_mode();
    netif_set_default(&cyw43_state.netif[CYW43_ITF_STA]);

    uint32_t auth = strlen(password) > 0
                    ? CYW43_AUTH_WPA2_AES_PSK
                    : CYW43_AUTH_OPEN;
    int error = cyw43_arch_wifi_connect_timeout_ms(ssid, password, auth, 15000);

    if (error != 0) {
        LOG_ERROR("Join failed (error %d) — wrong password or unreachable", error);
        cyw43_arch_disable_sta_mode();
        netif_set_default(&cyw43_state.netif[CYW43_ITF_AP]);
        join_status = JOIN_STATUS_WRONG_PASSWORD;
        snprintf(join_status_message, sizeof(join_status_message),
                 "Could not connect to %s. Check the password and try again.", ssid);
        join_requested = false;
        return false;
    }

    LOG_INFO("Associated with %s; checking internet…", ssid);
    bool internet = check_internet();

    /* Persist the credential regardless of internet result. */
    if (config_save_wifi(ssid, password) != 0) {
        LOG_ERROR("Failed to save Wi-Fi credential for %s", ssid);
    }

    /* Copy out for the caller (main.c ntp flow). */
    snprintf(selected_ssid, ssid_capacity, "%s", ssid);
    snprintf(selected_password, password_capacity, "%s", password);

    if (internet) {
        join_status = JOIN_STATUS_CONNECTED;
        snprintf(join_status_message, sizeof(join_status_message),
                 "Connected to %s with internet access.", ssid);
        LOG_INFO("Connected to %s with internet", ssid);
    } else {
        join_status = JOIN_STATUS_NO_INTERNET;
        snprintf(join_status_message, sizeof(join_status_message),
                 "Connected to %s, but no internet detected. "
                 "The device is now on your local network.", ssid);
        LOG_INFO("Connected to %s — no internet", ssid);
    }

    start_mdns();
    ap_should_stop = true;
    join_requested = false;

    /* Give the browser a moment to receive the status before the AP dies. */
    absolute_time_t pause = make_timeout_time_ms(2000);
    while (absolute_time_diff_us(get_absolute_time(), pause) > 0) {
        cyw43_arch_poll();
        sleep_ms(50);
    }

    return true;
}

static bool parse_uint32_value(const char *text, uint32_t *value)
{
    if (text == NULL || text[0] == '\0' || value == NULL) {
        return false;
    }

    uint32_t parsed = 0;
    for (const char *digit = text; *digit != '\0'; ++digit) {
        if (*digit < '0' || *digit > '9') {
            return false;
        }
        uint32_t next = (uint32_t)(*digit - '0');
        if (parsed > (UINT32_MAX - next) / 10u) {
            return false;
        }
        parsed = parsed * 10u + next;
    }

    *value = parsed;
    return true;
}

static const char *settings_cgi_handler(int index, int parameter_count,
                                        char *parameter_names[],
                                        char *parameter_values[]) {
    (void)index;

    bool found_secs = false;
    bool found_images_per_display = false;
    bool found_dashboard_enabled = false;
    bool dashboard_enabled = false;
    bool valid = true;
    uint32_t secs = 0;
    uint32_t images_per_display = 0;

    for (int i = 0; i < parameter_count && valid; ++i) {
        if (!parameter_names[i]) {
            continue;
        }
        if (strcmp(parameter_names[i], "sleep_secs") == 0) {
            if (found_secs || parameter_values[i] == NULL ||
                parameter_values[i][0] == '\0') {
                valid = false;
                break;
            }
            found_secs = true;
            if (!parse_uint32_value(parameter_values[i], &secs)) {
                valid = false;
            } else if (secs > 86400u) {
                secs = 86400u;
            }
        } else if (strcmp(parameter_names[i], "dashboard_enabled") == 0) {
            if (found_dashboard_enabled || parameter_values[i] == NULL ||
                strcmp(parameter_values[i], "1") != 0) {
                valid = false;
                break;
            }
            found_dashboard_enabled = true;
            dashboard_enabled = true;
        } else if (strcmp(parameter_names[i],
                          "dashboard_images_per_display") == 0) {
            if (found_images_per_display || parameter_values[i] == NULL ||
                parameter_values[i][0] == '\0') {
                valid = false;
                break;
            }
            found_images_per_display = true;
            valid = parse_uint32_value(parameter_values[i],
                                       &images_per_display);
        }
    }

    if (!found_secs || !found_images_per_display || !valid || secs < 1u ||
        images_per_display == 0) {
        return "/index.shtml";
    }
    if (secs > 86400u) {
        secs = 86400u;
    }

    if (!settings_save_requested) {
        settings_sleep_interval_s = secs;
        settings_dashboard_enabled = dashboard_enabled;
        settings_dashboard_images_per_display = images_per_display;
        settings_save_requested = true;
    }
    return "/index.shtml";
}

static bool serve_scan_page(char *selected_ssid, size_t ssid_capacity,
                            char *selected_password,
                            size_t password_capacity,
                            bool *update_requested) {
    if (config_init() != 0) {
        LOG_ERROR("Unable to load configuration.json; continuing with Wi-Fi scan page");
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

        /* Handle "forget" requests (remove credential from config). */
        if (forget_requested) {
            forget_requested = false;
            int result = config_forget_wifi(forget_ssid);
            if (result == 0) {
                LOG_INFO("Forgot Wi-Fi credential for: %s", forget_ssid);
            } else if (result == 1) {
                LOG_INFO("No saved credential found for: %s", forget_ssid);
            } else {
                LOG_ERROR("Failed to remove credential for: %s", forget_ssid);
            }
        }

        /* Handle Gallery and Dashboard settings save requests. */
        if (settings_save_requested) {
            settings_save_requested = false;
            if (config_save_gallery_settings(
                    settings_sleep_interval_s,
                    settings_dashboard_enabled ? 1 : 0,
                    settings_dashboard_images_per_display) == 0) {
                LOG_INFO("Saved Gallery settings: sleep %u s, Dashboard %s every %u pictures",
                         (unsigned int)settings_sleep_interval_s,
                         settings_dashboard_enabled ? "on" : "off",
                         (unsigned int)settings_dashboard_images_per_display);
            } else {
                LOG_ERROR("Failed to save Gallery and Dashboard settings");
            }
        }

        /* Handle "join" requests (new SSID + password from browser). */
        if (join_requested &&
            (!scan_started || !cyw43_wifi_scan_active(&cyw43_state))) {
            if (scan_started) {
                finish_scan();
            }
            if (handle_join_request(selected_ssid, ssid_capacity,
                                    selected_password, password_capacity)) {
                return true;
            }
        }

        /* Handle "connect" requests (use existing saved credential). */
        if (connect_requested &&
            (!scan_started || !cyw43_wifi_scan_active(&cyw43_state))) {
            if (scan_started) {
                finish_scan();
            }
            size_t credential_index = requested_credential_index;
            bool request_update = requested_update;
            connect_requested = false;
            if (connect_saved_network(credential_index, selected_ssid,
                                      ssid_capacity, selected_password,
                                      password_capacity)) {
                *update_requested = request_update;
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
                                  bool *update_requested,
                                  wifi_ap_scan_ready_callback on_ap_ready) {
    if (!selected_ssid || !selected_password || ssid_capacity == 0 ||
        password_capacity == 0 || !update_requested || !on_ap_ready) {
        LOG_ERROR("Wi-Fi setup requires credential output buffers and an AP-ready callback");
        return false;
    }
    selected_ssid[0] = '\0';
    selected_password[0] = '\0';
    *update_requested = false;
    connect_requested = false;
    requested_update = false;
    connection_status = CONNECTION_STATUS_IDLE;
    join_requested = false;
    forget_requested = false;
    join_status = JOIN_STATUS_IDLE;
    join_status_message[0] = '\0';
    ap_should_stop = false;
    settings_save_requested = false;
    settings_sleep_interval_s = 0;
    settings_dashboard_enabled = false;
    settings_dashboard_images_per_display = 0;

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
                                selected_password, password_capacity,
                                update_requested)) {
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
