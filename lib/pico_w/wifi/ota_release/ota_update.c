#include "ota_update.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "pico/stdlib.h"
#include "boot/bootrom_constants.h"
#include "boot/picoboot_constants.h"
#include "boot/picobin.h"
#include "ff.h"
#include "hw_config.h"
#include "log.h"
#include "lwip/altcp.h"
#include "lwip/altcp_tcp.h"
#include "lwip/altcp_tls.h"
#include "lwip/dns.h"
#include "lwip/pbuf.h"
#include "mbedtls/ssl.h"
#include "ota_root_ca.h"
#include "pico/bootrom.h"
#include "pico/cyw43_arch.h"
#include "pico/sha256.h"

#ifndef FIRMWARE_VERSION
#error FIRMWARE_VERSION must be provided by CMake
#endif

#define OTA_MANIFEST_URL \
    "https://github.com/NguyenLuongDuyKhanh/PhotoPainter_RP2350/releases/latest/download/ota-manifest.json"
#define OTA_FIRMWARE_URL \
    "https://github.com/NguyenLuongDuyKhanh/PhotoPainter_RP2350/releases/latest/download/epd.uf2"
#define OTA_MANIFEST_MAX_SIZE 1024u
#define OTA_UF2_MAX_SIZE (4u * 1024u * 1024u)
/*
 * Scratch buffer for one HTTP header line.  Must be large enough for any line
 * the parser acts on.  The largest is a Location: header whose value is a
 * signed GitHub CDN URL — currently ~929 bytes ("Location: " + ~919-byte URL).
 * OTA_URL_CAPACITY (2048) covers any realistic redirect URL; adding 16 bytes
 * gives headroom for the field name and colon-space prefix.
 * Lines that exceed this limit are silently discarded (they contain fields the
 * OTA client does not use, such as Content-Security-Policy).
 */
#define OTA_HTTP_HEADER_LINE_CAPACITY (OTA_URL_CAPACITY + 16u)
#define OTA_URL_CAPACITY 2048u
#define OTA_LOG_URL_MAX_LENGTH 160u
#define OTA_HOST_CAPACITY 160u
#define OTA_PATH_CAPACITY OTA_URL_CAPACITY
#define OTA_REDIRECT_LIMIT 4u
#define OTA_FILE_PATH "0:/firmware/epd.uf2.part"
#define UF2_BLOCK_SIZE 512u
#define UF2_PAYLOAD_SIZE 256u
#define UF2_FLAG_NOT_MAIN_FLASH 0x00000001u
#define UF2_FLAG_FAMILY_ID_PRESENT 0x00002000u
#define UF2_FLAG_ABSOLUTE 0x00008000u
#define UF2_FAMILY_RP2350_ARM_S 0xe48bff59u
#define FLASH_SECTOR_SIZE 4096u

typedef bool (*http_body_callback_t)(const uint8_t *data, size_t length,
                                     void *context);

typedef struct {
    uint32_t magic_start_0;
    uint32_t magic_start_1;
    uint32_t flags;
    uint32_t target_address;
    uint32_t payload_size;
    uint32_t block_number;
    uint32_t number_of_blocks;
    uint32_t family_id;
    uint8_t data[UF2_BLOCK_SIZE - 32u - sizeof(uint32_t)];
    uint32_t magic_end;
} __attribute__((packed)) uf2_block_t;

_Static_assert(sizeof(uf2_block_t) == UF2_BLOCK_SIZE, "UF2 block size mismatch");

typedef struct {
    struct altcp_pcb *pcb;
    char host[OTA_HOST_CAPACITY];
    char path[OTA_PATH_CAPACITY];
    char request[OTA_URL_CAPACITY + 256u];
    /* Streaming header parser state: one line at a time, no full-block buffer */
    char header_line[OTA_HTTP_HEADER_LINE_CAPACITY];
    size_t line_length;
    bool status_parsed;
    bool headers_received;
    bool complete;
    bool failed;
    int status;
    uint32_t content_length;
    bool has_content_length;
    size_t body_length;
    char location[OTA_URL_CAPACITY];
    const char *failure_reason;
    err_t transport_error;
    http_body_callback_t body_callback;
    void *body_context;
} https_request_t;

typedef struct {
    char version[24];
    uint32_t size;
    char sha256[65];
} ota_manifest_t;

typedef struct {
    uint8_t *buffer;
    size_t capacity;
    size_t used;
} buffer_sink_t;

static bool ascii_equal_case_insensitive(const char *left, const char *right) {
    while (*left && *right) {
        if (tolower((unsigned char)*left) != tolower((unsigned char)*right)) {
            return false;
        }
        ++left;
        ++right;
    }
    return *left == '\0' && *right == '\0';
}

static bool host_is_allowed(const char *host) {
    static const char *const allowed_hosts[] = {
        "github.com",
        "release-assets.githubusercontent.com",
        "objects.githubusercontent.com",
    };
    for (size_t i = 0; i < sizeof(allowed_hosts) / sizeof(allowed_hosts[0]);
         ++i) {
        if (ascii_equal_case_insensitive(host, allowed_hosts[i])) {
            return true;
        }
    }
    return false;
}

static bool parse_https_url(const char *url, char *host, size_t host_capacity,
                            char *path, size_t path_capacity,
                            const char **failure_reason) {
    static const char scheme[] = "https://";
    size_t url_length = strlen(url);
    if (url_length >= OTA_URL_CAPACITY) {
        *failure_reason = "URL exceeds supported length";
        return false;
    }
    if (strncmp(url, scheme, sizeof(scheme) - 1) != 0) {
        *failure_reason = "redirect URL is not HTTPS";
        return false;
    }

    const char *host_start = url + sizeof(scheme) - 1;
    const char *path_start = strchr(host_start, '/');
    size_t host_length =
        path_start ? (size_t)(path_start - host_start) : strlen(host_start);
    if (host_length == 0 || host_length >= host_capacity) {
        *failure_reason = "invalid or oversized host";
        return false;
    }
    memcpy(host, host_start, host_length);
    host[host_length] = '\0';

    if (strchr(host, '@') || strchr(host, '#') || strchr(host, '?')) {
        *failure_reason = "invalid URL authority";
        return false;
    }
    char *port = strchr(host, ':');
    if (port) {
        if (strcmp(port, ":443") != 0) {
            *failure_reason = "unsupported HTTPS port";
            return false;
        }
        *port = '\0';
    }
    if (!host_is_allowed(host)) {
        *failure_reason = "redirect host is not allowed";
        return false;
    }

    const char *request_path = path_start ? path_start : "/";
    if (strchr(request_path, '#') || strlen(request_path) >= path_capacity) {
        *failure_reason = "URL path exceeds supported length";
        return false;
    }
    snprintf(path, path_capacity, "%s", request_path);
    return true;
}

static void close_https_request(https_request_t *request, bool success) {
    if (request->pcb) {
        struct altcp_pcb *pcb = request->pcb;
        request->pcb = NULL;
        altcp_arg(pcb, NULL);
        altcp_poll(pcb, NULL, 0);
        altcp_recv(pcb, NULL);
        altcp_err(pcb, NULL);
        err_t close_error = altcp_close(pcb);
        if (close_error != ERR_OK) {
            altcp_abort(pcb);
        }
    }
    request->failed = !success;
    request->complete = true;
}

/* Parse the HTTP status line already stored (NUL-terminated) in line. */
static bool parse_http_status_line(https_request_t *request, char *line) {
    char *status_start = strchr(line, ' ');
    if (!status_start || strlen(status_start) < 4 ||
        !isdigit((unsigned char)status_start[1]) ||
        !isdigit((unsigned char)status_start[2]) ||
        !isdigit((unsigned char)status_start[3])) {
        request->failure_reason = "invalid HTTP status";
        return false;
    }
    request->status = (status_start[1] - '0') * 100 +
                      (status_start[2] - '0') * 10 + (status_start[3] - '0');
    return true;
}

/*
 * Parse a single header field line (NUL-terminated, CRLF already stripped).
 * Only Content-Length, Location, and Transfer-Encoding are acted upon;
 * every other header is silently discarded.
 */
static bool parse_http_header_field(https_request_t *request, char *line) {
    char *colon = strchr(line, ':');
    if (!colon) {
        request->failure_reason = "malformed HTTP header";
        return false;
    }
    *colon = '\0';
    char *value = colon + 1;
    while (*value == ' ' || *value == '\t') {
        ++value;
    }
    if (ascii_equal_case_insensitive(line, "Content-Length")) {
        if (request->has_content_length || !*value) {
            request->failure_reason = "invalid HTTP Content-Length";
            return false;
        }
        char *end = NULL;
        unsigned long parsed = strtoul(value, &end, 10);
        if (!end || *end != '\0' || parsed > OTA_UF2_MAX_SIZE) {
            request->failure_reason = "invalid HTTP Content-Length";
            return false;
        }
        request->content_length = (uint32_t)parsed;
        request->has_content_length = true;
    } else if (ascii_equal_case_insensitive(line, "Location")) {
        if (request->location[0] != '\0' || !*value) {
            request->failure_reason = "invalid redirect Location header";
            return false;
        }
        if (strlen(value) >= sizeof(request->location)) {
            request->failure_reason = "redirect URL exceeds supported length";
            return false;
        }
        snprintf(request->location, sizeof(request->location), "%s", value);
    } else if (ascii_equal_case_insensitive(line, "Transfer-Encoding")) {
        request->failure_reason = "unsupported HTTP Transfer-Encoding";
        return false;
    }
    return true;
}

/*
 * Validate the parsed header block once the blank line has been reached.
 * Called after all header lines have been processed.
 */
static bool validate_http_headers(https_request_t *request) {
    if (request->status == 200) {
        if (!request->has_content_length) {
            request->failure_reason = "HTTP response is missing Content-Length";
        }
        return request->has_content_length;
    }
    if (request->status >= 300 && request->status < 400 &&
        request->location[0] != '\0') {
        return true;
    }
    request->failure_reason = "unexpected HTTP response status";
    return false;
}

/*
 * Feed incoming TLS bytes into the streaming header parser.
 *
 * Header lines are accumulated one at a time in request->header_line (at most
 * OTA_HTTP_HEADER_LINE_CAPACITY bytes).  Each complete CRLF-terminated line is
 * parsed immediately and the scratch buffer is reset, so the parser never needs
 * to hold the entire response header block in memory.  Only the three fields
 * the OTA client cares about (status, Content-Length, Location) are extracted;
 * everything else — including large CSP or cookie headers — is discarded once
 * they exceed the scratch buffer capacity.
 *
 * The blank line that separates headers from the body triggers
 * validate_http_headers() and sets request->headers_received.  Any bytes that
 * arrive after the blank line are treated as body data.
 */
static bool consume_http_bytes(https_request_t *request, const uint8_t *data,
                               size_t length) {
    size_t cursor = 0;
    while (cursor < length && !request->headers_received) {
        char c = (char)data[cursor++];

        /* Ignore bare \r; the line is delimited by \n. */
        if (c == '\r') {
            continue;
        }

        if (c != '\n') {
            /* Accumulate the character.  +1 reserved for NUL terminator. */
            if (request->line_length + 1 >= sizeof(request->header_line)) {
                /*
                 * The line is longer than our scratch buffer.  For the status
                 * line or a field we care about this is a protocol error; for
                 * an oversized field we don't need (e.g. CSP) we can safely
                 * skip the rest of it by discarding characters until \n.
                 * Signal the overflow by setting line_length to the sentinel
                 * value SIZE_MAX so we know to discard until the next newline.
                 */
                request->line_length = SIZE_MAX;
            }
            if (request->line_length != SIZE_MAX) {
                request->header_line[request->line_length++] = c;
            }
            continue;
        }

        /* We have a complete line (\n reached). */
        if (request->line_length == SIZE_MAX) {
            /* The line was overlong and was being discarded; reset. */
            if (!request->status_parsed) {
                /*
                 * An overlong status line is always a protocol error because
                 * the status line must fit within OTA_HTTP_HEADER_LINE_CAPACITY.
                 */
                request->failure_reason = "HTTP status line exceeds limit";
                return false;
            }
            request->line_length = 0;
            continue;
        }

        request->header_line[request->line_length] = '\0';

        if (!request->status_parsed) {
            /* First line is the HTTP status line. */
            if (!parse_http_status_line(request, request->header_line)) {
                return false;
            }
            request->status_parsed = true;
            request->line_length = 0;
            continue;
        }

        if (request->line_length == 0) {
            /* Blank line: end of headers. */
            if (!validate_http_headers(request)) {
                return false;
            }
            request->headers_received = true;
            break;
        }

        if (!parse_http_header_field(request, request->header_line)) {
            return false;
        }
        request->line_length = 0;
    }

    size_t body_length = length - cursor;
    if (body_length == 0 || request->status != 200) {
        return true;
    }
    if (request->body_length > request->content_length ||
        body_length > request->content_length - request->body_length ||
        !request->body_callback(data + cursor, body_length,
                                request->body_context)) {
        request->failure_reason =
            "HTTP body exceeded expected size or sink capacity";
        return false;
    }
    request->body_length += body_length;
    return true;
}

static err_t https_client_recv(void *arg, struct altcp_pcb *pcb,
                               struct pbuf *packet, err_t err) {
    https_request_t *request = (https_request_t *)arg;
    if (!packet) {
        bool success = err == ERR_OK && request->headers_received &&
                       ((request->status == 200 &&
                         request->body_length == request->content_length) ||
                        (request->status >= 300 && request->status < 400));
        if (!success && !request->failure_reason) {
            request->failure_reason =
                err == ERR_OK ? "HTTP response closed before completion"
                              : "TLS/connection receive error";
            request->transport_error = err;
        }
        close_https_request(request, success);
        return ERR_OK;
    }
    if (err != ERR_OK) {
        request->failure_reason = "TLS/connection receive error";
        request->transport_error = err;
        pbuf_free(packet);
        close_https_request(request, false);
        return ERR_ABRT;
    }

    u16_t received_length = packet->tot_len;
    for (struct pbuf *segment = packet; segment; segment = segment->next) {
        if (!consume_http_bytes(request, segment->payload, segment->len)) {
            if (!request->failure_reason) {
                request->failure_reason = "invalid HTTP response";
            }
            pbuf_free(packet);
            close_https_request(request, false);
            return ERR_ABRT;
        }
    }
    altcp_recved(pcb, received_length);
    pbuf_free(packet);
    return ERR_OK;
}

static err_t https_client_poll(void *arg, struct altcp_pcb *pcb) {
    (void)pcb;
    https_request_t *request = (https_request_t *)arg;
    request->failure_reason = "HTTPS request timed out";
    close_https_request(request, false);
    return ERR_OK;
}

static void https_client_error(void *arg, err_t err) {
    https_request_t *request = (https_request_t *)arg;
    request->pcb = NULL;
    request->failed = true;
    request->complete = true;
    request->failure_reason = "TLS/connection error";
    request->transport_error = err;
}

static err_t https_client_connected(void *arg, struct altcp_pcb *pcb,
                                    err_t err) {
    https_request_t *request = (https_request_t *)arg;
    if (err != ERR_OK) {
        request->failure_reason = "TLS handshake/connect failed";
        request->transport_error = err;
        close_https_request(request, false);
        return ERR_OK;
    }
    size_t request_length = strlen(request->request);
    err_t write_error = altcp_write(pcb, request->request,
                                    (u16_t)request_length, TCP_WRITE_FLAG_COPY);
    if (write_error != ERR_OK || altcp_output(pcb) != ERR_OK) {
        request->failure_reason = "failed to send HTTPS request";
        close_https_request(request, false);
    }
    return ERR_OK;
}

static void https_dns_found(const char *hostname, const ip_addr_t *address,
                            void *arg) {
    (void)hostname;
    https_request_t *request = (https_request_t *)arg;
    if (!address || !request->pcb) {
        request->failure_reason = "DNS lookup failed";
        close_https_request(request, false);
        return;
    }
    err_t connect_error =
        altcp_connect(request->pcb, address, 443, https_client_connected);
    if (connect_error != ERR_OK) {
        request->failure_reason = "failed to start TLS connection";
        request->transport_error = connect_error;
        close_https_request(request, false);
    }
}

static bool https_request_once(struct altcp_tls_config *tls_config,
                               const char *url,
                               http_body_callback_t body_callback,
                               void *body_context, https_request_t *result) {
    memset(result, 0, sizeof(*result));
    result->body_callback = body_callback;
    result->body_context = body_context;
    if (!parse_https_url(url, result->host, sizeof(result->host), result->path,
                         sizeof(result->path), &result->failure_reason)) {
        return false;
    }
    int request_length = snprintf(result->request, sizeof(result->request),
                                  "GET %s HTTP/1.1\r\nHost: %s\r\n"
                                  "User-Agent: PhotoPainter-RP2350/%s\r\n"
                                  "Accept: application/octet-stream\r\n"
                                  "Connection: close\r\n\r\n",
                                  result->path, result->host, FIRMWARE_VERSION);
    if (request_length < 0 ||
        (size_t)request_length >= sizeof(result->request)) {
        result->failure_reason = "HTTP request exceeds supported length";
        return false;
    }

    result->pcb = altcp_tls_new(tls_config, IPADDR_TYPE_ANY);
    if (!result->pcb) {
        result->failure_reason = "unable to allocate TLS connection";
        return false;
    }
    altcp_arg(result->pcb, result);
    altcp_poll(result->pcb, https_client_poll, 60);
    altcp_recv(result->pcb, https_client_recv);
    altcp_err(result->pcb, https_client_error);
    if (mbedtls_ssl_set_hostname(altcp_tls_context(result->pcb),
                                 result->host) != 0) {
        result->failure_reason = "TLS hostname setup failed";
        close_https_request(result, false);
        return false;
    }

    ip_addr_t address;
    cyw43_arch_lwip_begin();
    err_t dns_error =
        dns_gethostbyname(result->host, &address, https_dns_found, result);
    if (dns_error == ERR_OK) {
        https_dns_found(result->host, &address, result);
    } else if (dns_error != ERR_INPROGRESS) {
        result->failure_reason = "DNS lookup could not be started";
        result->transport_error = dns_error;
        close_https_request(result, false);
    }
    cyw43_arch_lwip_end();

    while (!result->complete) {
        cyw43_arch_poll();
        sleep_ms(2);
    }
    return !result->failed;
}

static void log_https_request_url(const char *url) {
    const char *query = strchr(url, '?');
    size_t url_length = query ? (size_t)(query - url) : strlen(url);
    bool truncated = url_length > OTA_LOG_URL_MAX_LENGTH;
    if (truncated) {
        url_length = OTA_LOG_URL_MAX_LENGTH;
    }
    LOG_ERROR("HTTPS request URL: %.*s%s%s", (int)url_length, url,
              truncated ? "..." : "", query ? "?<redacted>" : "");
}

static bool https_get(struct altcp_tls_config *tls_config, const char *url,
                      http_body_callback_t body_callback, void *body_context,
                      uint32_t expected_length) {
    static char current_url[OTA_URL_CAPACITY];
    if (strlen(url) >= sizeof(current_url)) {
        LOG_ERROR("Initial OTA URL exceeds supported length");
        return false;
    }
    snprintf(current_url, sizeof(current_url), "%s", url);

    for (unsigned int redirect = 0; redirect <= OTA_REDIRECT_LIMIT;
         ++redirect) {
        static https_request_t response;
        if (!https_request_once(tls_config, current_url, body_callback,
                                body_context, &response)) {
            log_https_request_url(current_url);
            LOG_ERROR("HTTPS request failed at redirect %u (%s, URL length %u)",
                      redirect,
                      response.failure_reason ? response.failure_reason
                                              : "unknown transport error",
                      (unsigned int)strlen(current_url));
            if (response.transport_error != ERR_OK) {
                LOG_ERROR("lwIP HTTPS error code: %d",
                          (int)response.transport_error);
            }
            if (response.status != 0) {
                LOG_ERROR("HTTPS server returned status %d", response.status);
            }
            return false;
        }
        if (response.status == 200) {
            if (expected_length == 0) {
                return response.content_length > 0 &&
                       response.body_length == response.content_length;
            }
            if (response.content_length != expected_length ||
                response.body_length != expected_length) {
                LOG_ERROR(
                    "HTTPS body length mismatch (%u expected, %u received)",
                    (unsigned int)expected_length,
                    (unsigned int)response.body_length);
                return false;
            }
            return true;
        }
        if (response.status < 300 || response.status >= 400) {
            LOG_ERROR("Unexpected HTTPS response status %d", response.status);
            return false;
        }
        if (redirect == OTA_REDIRECT_LIMIT) {
            LOG_ERROR("HTTPS redirect limit exceeded");
            return false;
        }
        size_t location_length = strlen(response.location);
        if (location_length >= sizeof(current_url)) {
            LOG_ERROR("HTTPS redirect URL exceeds supported length (%u bytes)",
                      (unsigned int)location_length);
            return false;
        }
        snprintf(current_url, sizeof(current_url), "%s", response.location);
    }
    return false;
}

static bool copy_body_to_buffer(const uint8_t *data, size_t length,
                                void *context) {
    buffer_sink_t *sink = context;
    if (sink->used > sink->capacity ||
        length > sink->capacity - sink->used) {
        return false;
    }
    memcpy(sink->buffer + sink->used, data, length);
    sink->used += length;
    return true;
}

static bool write_body_to_file(const uint8_t *data, size_t length,
                               void *context) {
    FIL *file = (FIL *)context;
    UINT written = 0;
    FRESULT result = f_write(file, data, (UINT)length, &written);
    if (result != FR_OK || written != length) {
        LOG_ERROR("Unable to write downloaded firmware to SD card (%d)",
                  result);
        return false;
    }
    return true;
}

static bool json_string(const char *json, const char *key, char *output,
                        size_t output_capacity) {
    char key_pattern[48];
    int key_length = snprintf(key_pattern, sizeof(key_pattern), "\"%s\"", key);
    if (key_length < 0 || (size_t)key_length >= sizeof(key_pattern)) {
        return false;
    }
    const char *position = strstr(json, key_pattern);
    if (!position || (position = strchr(position, ':')) == NULL) {
        return false;
    }
    ++position;
    while (isspace((unsigned char)*position)) {
        ++position;
    }
    if (*position++ != '"') {
        return false;
    }
    size_t length = 0;
    while (*position && *position != '"') {
        if (*position == '\\' || (unsigned char)*position < 0x20 ||
            length + 1 >= output_capacity) {
            return false;
        }
        output[length++] = *position++;
    }
    if (*position != '"' || length == 0) {
        return false;
    }
    output[length] = '\0';
    return true;
}

static bool json_size(const char *json, const char *key, uint32_t *value) {
    char key_pattern[48];
    int key_length = snprintf(key_pattern, sizeof(key_pattern), "\"%s\"", key);
    if (key_length < 0 || (size_t)key_length >= sizeof(key_pattern)) {
        return false;
    }
    const char *position = strstr(json, key_pattern);
    if (!position || (position = strchr(position, ':')) == NULL) {
        return false;
    }
    ++position;
    while (isspace((unsigned char)*position)) {
        ++position;
    }
    if (!isdigit((unsigned char)*position)) {
        return false;
    }
    char *end = NULL;
    unsigned long parsed = strtoul(position, &end, 10);
    if (!end || (*end != ',' && *end != '}' && !isspace((unsigned char)*end)) ||
        parsed == 0 || parsed > OTA_UF2_MAX_SIZE) {
        return false;
    }
    *value = (uint32_t)parsed;
    return true;
}

static bool parse_manifest(const char *json, ota_manifest_t *manifest) {
    char board[16];
    if (!json_string(json, "version", manifest->version,
                     sizeof(manifest->version)) ||
        !json_string(json, "board", board, sizeof(board)) ||
        strcmp(board, "pico2_w") != 0 ||
        !json_string(json, "sha256", manifest->sha256,
                     sizeof(manifest->sha256)) ||
        !json_size(json, "size", &manifest->size) ||
        strlen(manifest->sha256) != 64) {
        return false;
    }
    for (size_t i = 0; i < sizeof(manifest->sha256) - 1; ++i) {
        if (!isxdigit((unsigned char)manifest->sha256[i])) {
            return false;
        }
    }
    return true;
}

static bool parse_version(const char *version, uint32_t parts[3]) {
    const char *cursor = version;
    for (size_t i = 0; i < 3; ++i) {
        if (!isdigit((unsigned char)*cursor)) {
            return false;
        }
        char *end = NULL;
        unsigned long parsed = strtoul(cursor, &end, 10);
        if (!end || parsed > UINT32_MAX) {
            return false;
        }
        parts[i] = (uint32_t)parsed;
        if (i < 2) {
            if (*end != '.') {
                return false;
            }
            cursor = end + 1;
        } else if (*end != '\0') {
            return false;
        }
    }
    return true;
}

static bool is_newer_version(const char *candidate, const char *current) {
    uint32_t candidate_parts[3];
    uint32_t current_parts[3];
    if (!parse_version(candidate, candidate_parts) ||
        !parse_version(current, current_parts)) {
        return false;
    }
    for (size_t i = 0; i < 3; ++i) {
        if (candidate_parts[i] != current_parts[i]) {
            return candidate_parts[i] > current_parts[i];
        }
    }
    return false;
}

static bool sha256_file(FIL *file, char output[65]) {
    if (f_lseek(file, 0) != FR_OK) {
        return false;
    }
    pico_sha256_state_t state;
    if (pico_sha256_start_blocking(&state, SHA256_BIG_ENDIAN, true) != PICO_OK) {
        return false;
    }

    uint8_t buffer[1024] __attribute__((aligned(4)));
    sha256_result_t digest;
    for (;;) {
        UINT bytes_read = 0;
        FRESULT result = f_read(file, buffer, sizeof(buffer), &bytes_read);
        if (result != FR_OK) {
            pico_sha256_cleanup(&state);
            return false;
        }
        if (bytes_read == 0) {
            break;
        }
        pico_sha256_update_blocking(&state, buffer, bytes_read);
    }
    pico_sha256_finish(&state, &digest);

    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(digest.bytes); ++i) {
        output[i * 2] = hex[digest.bytes[i] >> 4];
        output[i * 2 + 1] = hex[digest.bytes[i] & 0x0f];
    }
    output[64] = '\0';
    return f_lseek(file, 0) == FR_OK;
}

static bool read_uf2_block(FIL *file, uint32_t block_index,
                           uf2_block_t *block) {
    if (f_lseek(file, (FSIZE_t)block_index * UF2_BLOCK_SIZE) != FR_OK) {
        return false;
    }
    UINT bytes_read = 0;
    FRESULT result = f_read(file, block, sizeof(*block), &bytes_read);
    return result == FR_OK && bytes_read == sizeof(*block);
}

static bool uf2_block_has_valid_markers(const uf2_block_t *block) {
    return block->magic_start_0 == 0x0a324655u &&
           block->magic_start_1 == 0x9e5d5157u &&
           block->magic_end == 0x0ab16f30u;
}

static bool validate_uf2(FIL *file, uint32_t file_size,
                         uint32_t *data_block_count, uint32_t *image_size) {
    if (file_size < 3u * UF2_BLOCK_SIZE ||
        file_size % UF2_BLOCK_SIZE != 0 ||
        f_size(file) != file_size) {
        LOG_ERROR("UF2 file size is invalid");
        return false;
    }

    uf2_block_t block __attribute__((aligned(4)));
    if (!read_uf2_block(file, 0, &block) ||
        !uf2_block_has_valid_markers(&block) ||
        (block.flags & UF2_FLAG_ABSOLUTE) == 0 ||
        (block.flags & UF2_FLAG_FAMILY_ID_PRESENT) == 0 ||
        (block.flags & UF2_FLAG_NOT_MAIN_FLASH) != 0 ||
        block.payload_size != UF2_PAYLOAD_SIZE || block.block_number != 0 ||
        block.number_of_blocks != 2) {
        LOG_ERROR("UF2 absolute metadata block is invalid");
        return false;
    }

    uint32_t total_blocks = file_size / UF2_BLOCK_SIZE;
    uint32_t data_blocks = total_blocks - 1;
    if (data_blocks == 0 ||
        (uint64_t)data_blocks * UF2_PAYLOAD_SIZE > UINT32_MAX) {
        return false;
    }

    for (uint32_t index = 0; index < data_blocks; ++index) {
        if (!read_uf2_block(file, index + 1, &block) ||
            !uf2_block_has_valid_markers(&block) ||
            (block.flags & UF2_FLAG_ABSOLUTE) != 0 ||
            (block.flags & UF2_FLAG_NOT_MAIN_FLASH) != 0 ||
            (block.flags & UF2_FLAG_FAMILY_ID_PRESENT) == 0 ||
            block.family_id != UF2_FAMILY_RP2350_ARM_S ||
            block.payload_size != UF2_PAYLOAD_SIZE ||
            block.block_number != index ||
            block.number_of_blocks != data_blocks ||
            block.target_address != XIP_BASE + index * UF2_PAYLOAD_SIZE) {
            LOG_ERROR("UF2 application block %u is invalid",
                      (unsigned int)index);
            return false;
        }
    }

    *data_block_count = data_blocks;
    *image_size = data_blocks * UF2_PAYLOAD_SIZE;
    return f_lseek(file, 0) == FR_OK;
}

static bool find_update_partition(uint8_t *workarea, size_t workarea_size,
                                  uint32_t image_size,
                                  resident_partition_t *partition,
                                  uint32_t *partition_start_address,
                                  uint32_t *partition_size) {
    rom_flash_flush_cache();
    int result = rom_get_uf2_target_partition(
        workarea, (uint32_t)workarea_size, UF2_FAMILY_RP2350_ARM_S, partition);
    if (result != BOOTROM_OK) {
        LOG_ERROR("No inactive RP2350 application partition is available (%d)",
                  result);
        return false;
    }

    uint32_t first_sector =
        (partition->permissions_and_location &
         PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_BITS) >>
        PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_LSB;
    uint32_t last_sector =
        (partition->permissions_and_location &
         PICOBIN_PARTITION_LOCATION_LAST_SECTOR_BITS) >>
        PICOBIN_PARTITION_LOCATION_LAST_SECTOR_LSB;
    if (last_sector < first_sector) {
        return false;
    }

    uint32_t start_offset = first_sector * FLASH_SECTOR_SIZE;
    uint32_t size = (last_sector - first_sector + 1) * FLASH_SECTOR_SIZE;
    if (image_size > size) {
        LOG_ERROR("UF2 image (%u bytes) exceeds inactive slot (%u bytes)",
                  (unsigned int)image_size, (unsigned int)size);
        return false;
    }

    *partition_start_address = XIP_BASE + start_offset;
    *partition_size = size;
    return true;
}

static bool flash_uf2(FIL *file, uint32_t file_size, uint32_t block_count,
                      uint32_t image_size, uint32_t target_address,
                      const char *expected_sha256) {
    uf2_block_t block __attribute__((aligned(4)));
    pico_sha256_state_t hash_state;
    sha256_result_t digest;
    char actual_sha256[65];
    static const char hex[] = "0123456789abcdef";
    if (pico_sha256_start_blocking(&hash_state, SHA256_BIG_ENDIAN, true) !=
        PICO_OK) {
        return false;
    }

    if (f_lseek(file, 0) != FR_OK ||
        !read_uf2_block(file, 0, &block) ||
        !uf2_block_has_valid_markers(&block) ||
        (block.flags & UF2_FLAG_ABSOLUTE) == 0 ||
        (block.flags & UF2_FLAG_NOT_MAIN_FLASH) != 0 ||
        (block.flags & UF2_FLAG_FAMILY_ID_PRESENT) == 0 ||
        block.payload_size != UF2_PAYLOAD_SIZE || block.block_number != 0 ||
        block.number_of_blocks != 2) {
        pico_sha256_cleanup(&hash_state);
        return false;
    }
    pico_sha256_update_blocking(&hash_state, (const uint8_t *)&block,
                                sizeof(block));
    uint32_t erased_sector = UINT32_MAX;
    for (uint32_t index = 0; index < block_count; ++index) {
        if (!read_uf2_block(file, index + 1, &block) ||
            !uf2_block_has_valid_markers(&block) ||
            (block.flags & UF2_FLAG_ABSOLUTE) != 0 ||
            (block.flags & UF2_FLAG_NOT_MAIN_FLASH) != 0 ||
            (block.flags & UF2_FLAG_FAMILY_ID_PRESENT) == 0 ||
            block.block_number != index ||
            block.number_of_blocks != block_count ||
            block.family_id != UF2_FAMILY_RP2350_ARM_S ||
            block.payload_size != UF2_PAYLOAD_SIZE ||
            block.target_address != XIP_BASE + index * UF2_PAYLOAD_SIZE) {
            LOG_ERROR("UF2 changed during installation");
            pico_sha256_cleanup(&hash_state);
            return false;
        }

        pico_sha256_update_blocking(&hash_state, (const uint8_t *)&block,
                                    sizeof(block));
        uint32_t destination =
            target_address + block.target_address - XIP_BASE;
        uint32_t sector = (destination - XIP_BASE) / FLASH_SECTOR_SIZE;
        if (sector != erased_sector) {
            cflash_flags_t flags = {
                .flags = (CFLASH_OP_VALUE_ERASE << CFLASH_OP_LSB) |
                         (CFLASH_SECLEVEL_VALUE_SECURE << CFLASH_SECLEVEL_LSB) |
                         (CFLASH_ASPACE_VALUE_STORAGE << CFLASH_ASPACE_LSB),
            };
            int result = rom_flash_op(
                flags, (destination / FLASH_SECTOR_SIZE) * FLASH_SECTOR_SIZE,
                FLASH_SECTOR_SIZE, NULL);
            if (result != BOOTROM_OK) {
                LOG_ERROR("Unable to erase OTA flash sector (%d)", result);
                pico_sha256_cleanup(&hash_state);
                return false;
            }
            erased_sector = sector;
        }

        cflash_flags_t flags = {
            .flags = (CFLASH_OP_VALUE_PROGRAM << CFLASH_OP_LSB) |
                     (CFLASH_SECLEVEL_VALUE_SECURE << CFLASH_SECLEVEL_LSB) |
                     (CFLASH_ASPACE_VALUE_STORAGE << CFLASH_ASPACE_LSB),
        };
        int result = rom_flash_op(flags, destination, UF2_PAYLOAD_SIZE,
                                  block.data);
        if (result != BOOTROM_OK) {
            LOG_ERROR("Unable to program OTA flash block (%d)", result);
            pico_sha256_cleanup(&hash_state);
            return false;
        }
    }
    pico_sha256_finish(&hash_state, &digest);
    for (size_t i = 0; i < sizeof(digest.bytes); ++i) {
        actual_sha256[i * 2] = hex[digest.bytes[i] >> 4];
        actual_sha256[i * 2 + 1] = hex[digest.bytes[i] & 0x0f];
    }
    actual_sha256[64] = '\0';
    if (!ascii_equal_case_insensitive(actual_sha256, expected_sha256)) {
        LOG_ERROR("UF2 changed while programming the inactive slot");
        return false;
    }
    if (f_size(file) != file_size ||
        image_size != block_count * UF2_PAYLOAD_SIZE) {
        return false;
    }

    /*
     * Read back each written block via rom_flash_op with CFLASH_ASPACE_VALUE_STORAGE
     * and compare against the staged file.
     *
     * XIP virtual addresses cannot be used here because the RP2350 QMI ATRANS
     * registers remap the XIP window to the currently running partition slot.
     * When the device boots from Slot B, reading XIP address 0x10002000 returns
     * data from Slot B's corresponding offset, not from Slot A where the new
     * image was just written.  CFLASH_ASPACE_VALUE_STORAGE bypasses ATRANS and
     * addresses flash directly, matching the convention used during the write.
     */
    uint8_t readback_buf[UF2_PAYLOAD_SIZE] __attribute__((aligned(4)));
    for (uint32_t index = 0; index < block_count; ++index) {
        uint32_t flash_addr = target_address + index * UF2_PAYLOAD_SIZE;
        cflash_flags_t rb_flags = {
            .flags = (CFLASH_OP_VALUE_READ << CFLASH_OP_LSB) |
                     (CFLASH_SECLEVEL_VALUE_SECURE << CFLASH_SECLEVEL_LSB) |
                     (CFLASH_ASPACE_VALUE_STORAGE << CFLASH_ASPACE_LSB),
        };
        int rb_result = rom_flash_op(rb_flags, flash_addr, UF2_PAYLOAD_SIZE,
                                     readback_buf);
        if (rb_result != BOOTROM_OK) {
            LOG_ERROR("OTA flash read-back failed at block %u (%d)",
                      (unsigned int)index, rb_result);
            return false;
        }
        if (!read_uf2_block(file, index + 1, &block) ||
            memcmp(readback_buf, block.data, UF2_PAYLOAD_SIZE) != 0) {
            LOG_ERROR("OTA flash read-back verification failed at block %u",
                      (unsigned int)index);
            return false;
        }
    }
    return f_lseek(file, 0) == FR_OK;
}

static bool mount_ota_sd_card(sd_card_t **card, bool *mounted_here) {
    *card = sd_get_by_num(0);
    *mounted_here = false;
    if (!*card) {
        LOG_ERROR("No SD card is configured for OTA staging");
        return false;
    }
    if (log_is_active()) {
        return true;
    }
    FRESULT result = f_mount(&(*card)->fatfs, (*card)->pcName, 1);
    if (result != FR_OK) {
        LOG_ERROR("Unable to mount SD card for OTA staging (%d)", result);
        return false;
    }
    *mounted_here = true;
    return true;
}

static void unmount_ota_sd_card(sd_card_t *card, bool mounted_here) {
    if (mounted_here && card) {
        FRESULT result = f_unmount(card->pcName);
        if (result != FR_OK) {
            LOG_ERROR("Unable to unmount SD card after OTA (%d)", result);
        }
    }
}

static bool fetch_manifest(struct altcp_tls_config *tls_config,
                           ota_manifest_t *manifest) {
    static uint8_t buffer[OTA_MANIFEST_MAX_SIZE + 1];
    buffer_sink_t sink = {
        .buffer = buffer,
        .capacity = OTA_MANIFEST_MAX_SIZE,
        .used = 0,
    };
    if (!https_get(tls_config, OTA_MANIFEST_URL, copy_body_to_buffer, &sink,
                   0)) {
        return false;
    }
    buffer[sink.used] = '\0';
    return parse_manifest((const char *)buffer, manifest);
}

ota_update_result_t ota_update_run(const char *ssid, const char *password,
                                   time_t ntp_epoch) {
    if (!ssid || !password || ntp_epoch < 1704067200) {
        LOG_ERROR("OTA requires Wi-Fi credentials and a valid NTP time");
        return OTA_UPDATE_FAILED;
    }
    struct timeval now = {.tv_sec = ntp_epoch, .tv_usec = 0};
    if (settimeofday(&now, NULL) != 0) {
        LOG_ERROR("Unable to set system time for HTTPS certificate checks");
        return OTA_UPDATE_FAILED;
    }

    if (cyw43_arch_init()) {
        LOG_ERROR("Unable to initialize Wi-Fi for OTA");
        return OTA_UPDATE_FAILED;
    }
    cyw43_arch_enable_sta_mode();
    if (cyw43_arch_wifi_connect_timeout_ms(
            ssid, password, CYW43_AUTH_WPA2_AES_PSK, 30000) != 0) {
        LOG_ERROR("Unable to connect to Wi-Fi for OTA");
        cyw43_arch_disable_sta_mode();
        cyw43_arch_deinit();
        return OTA_UPDATE_FAILED;
    }

    ota_update_result_t result = OTA_UPDATE_FAILED;
    struct altcp_tls_config *tls_config = altcp_tls_create_config_client(
        (const uint8_t *)ota_root_certificates,
        sizeof(ota_root_certificates));
    if (!tls_config) {
        LOG_ERROR("Unable to initialize verified HTTPS for OTA");
        goto cleanup_wifi;
    }

    ota_manifest_t manifest = {0};
    if (!fetch_manifest(tls_config, &manifest)) {
        LOG_ERROR("GitHub OTA manifest validation failed");
        goto cleanup_tls;
    }
    uint32_t manifest_version[3];
    if (!parse_version(manifest.version, manifest_version)) {
        LOG_ERROR("GitHub OTA manifest has an invalid firmware version");
        goto cleanup_tls;
    }
    if (!is_newer_version(manifest.version, FIRMWARE_VERSION)) {
        LOG_INFO("No newer OTA release (current %s, latest %s)",
                 FIRMWARE_VERSION, manifest.version);
        result = OTA_UPDATE_CURRENT;
        goto cleanup_tls;
    }
    LOG_INFO("Downloading firmware %s (%u bytes)", manifest.version,
             (unsigned int)manifest.size);

    sd_card_t *card = NULL;
    bool mounted_here = false;
    if (!mount_ota_sd_card(&card, &mounted_here)) {
        goto cleanup_tls;
    }
    FRESULT fs_result = f_mkdir("0:/firmware");
    if (fs_result != FR_OK && fs_result != FR_EXIST) {
        LOG_ERROR("Unable to create OTA staging directory (%d)", fs_result);
        unmount_ota_sd_card(card, mounted_here);
        goto cleanup_tls;
    }

    FIL file;
    fs_result = f_open(&file, OTA_FILE_PATH,
                       FA_CREATE_ALWAYS | FA_WRITE | FA_READ);
    if (fs_result != FR_OK) {
        LOG_ERROR("Unable to create OTA staging file (%d)", fs_result);
        unmount_ota_sd_card(card, mounted_here);
        goto cleanup_tls;
    }

    if (!https_get(tls_config, OTA_FIRMWARE_URL, write_body_to_file, &file,
                   manifest.size)) {
        LOG_ERROR("Firmware download failed");
        f_close(&file);
        f_unlink(OTA_FILE_PATH);
        unmount_ota_sd_card(card, mounted_here);
        goto cleanup_tls;
    }
    fs_result = f_sync(&file);
    if (fs_result != FR_OK) {
        LOG_ERROR("Unable to sync staged firmware (%d)", fs_result);
        f_close(&file);
        f_unlink(OTA_FILE_PATH);
        unmount_ota_sd_card(card, mounted_here);
        goto cleanup_tls;
    }

    char actual_sha256[65];
    if (!sha256_file(&file, actual_sha256) ||
        !ascii_equal_case_insensitive(actual_sha256, manifest.sha256)) {
        LOG_ERROR("Staged firmware SHA-256 does not match the release manifest");
        f_close(&file);
        f_unlink(OTA_FILE_PATH);
        unmount_ota_sd_card(card, mounted_here);
        goto cleanup_tls;
    }

    uint32_t data_block_count = 0;
    uint32_t image_size = 0;
    if (!validate_uf2(&file, manifest.size, &data_block_count, &image_size)) {
        LOG_ERROR("Staged file is not a valid Pico 2 W UF2 image");
        f_close(&file);
        f_unlink(OTA_FILE_PATH);
        unmount_ota_sd_card(card, mounted_here);
        goto cleanup_tls;
    }

    cyw43_arch_disable_sta_mode();
    cyw43_arch_deinit();
    altcp_tls_free_config(tls_config);
    tls_config = NULL;

    static uint8_t workarea[4 * 1024] __attribute__((aligned(4)));
    resident_partition_t partition;
    uint32_t partition_start_address = 0;
    uint32_t partition_size = 0;
    if (!find_update_partition(workarea, sizeof(workarea), image_size,
                               &partition, &partition_start_address,
                               &partition_size)) {
        f_close(&file);
        f_unlink(OTA_FILE_PATH);
        unmount_ota_sd_card(card, mounted_here);
        return OTA_UPDATE_FAILED;
    }
    LOG_INFO("Installing UF2 in inactive flash slot at 0x%08x (%u bytes)",
             (unsigned int)partition_start_address,
             (unsigned int)partition_size);
    if (!flash_uf2(&file, manifest.size,
                   data_block_count, image_size,
                   partition_start_address, manifest.sha256)) {
        f_close(&file);
        f_unlink(OTA_FILE_PATH);
        unmount_ota_sd_card(card, mounted_here);
        return OTA_UPDATE_FAILED;
    }

    fs_result = f_close(&file);
    if (fs_result != FR_OK) {
        LOG_ERROR("Unable to close staged firmware (%d)", fs_result);
        unmount_ota_sd_card(card, mounted_here);
        return OTA_UPDATE_FAILED;
    }
    fs_result = f_unlink(OTA_FILE_PATH);
    if (fs_result != FR_OK && fs_result != FR_NO_FILE) {
        LOG_ERROR("Unable to remove staged OTA file (%d)", fs_result);
        unmount_ota_sd_card(card, mounted_here);
        return OTA_UPDATE_FAILED;
    }
    unmount_ota_sd_card(card, mounted_here);

    LOG_INFO("OTA image verified; rebooting into the try-before-you-buy slot");
    int reboot_result =
        rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE |
                       REBOOT2_FLAG_NO_RETURN_ON_SUCCESS,
                   1000, partition_start_address, 0);
    LOG_ERROR("RP2350 update reboot failed (%d)", reboot_result);
    return OTA_UPDATE_FAILED;

cleanup_tls:
    if (tls_config) {
        altcp_tls_free_config(tls_config);
    }
cleanup_wifi:
    cyw43_arch_disable_sta_mode();
    cyw43_arch_deinit();
    return result;
}
