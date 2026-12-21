#include "log.h"

#include "ff.h"
#include "hw_config.h"

#include <errno.h>
#include <stdlib.h>
#include <time.h>

#include "pico/time.h"

#define LOG_FILE_LIMIT (8u * 1024u)
#define LOG_PATH_CAPACITY 80
#define PENDING_LOG_CAPACITY 2048
#define CACHED_TIME_PATH "0:/cached.json"
#define CACHED_TIME_CAPACITY 64

static char log_path[LOG_PATH_CAPACITY];
static char pending_logs[PENDING_LOG_CAPACITY];
static size_t pending_logs_length;
static FSIZE_t log_file_size;
static struct tm log_file_date;
static time_t log_epoch;
static uint64_t log_epoch_anchor_us;
static int startup_attempted;
static int logger_active;
static int has_log_file;
static int has_log_time;

static void report_fatfs_error(const char *operation, FRESULT result)
{
    printf("[ERROR] [logger] %s failed (%d)\n", operation, result);
}

static void unmount_after_start_failure(const char *drive)
{
    FRESULT result = f_unmount(drive);
    if (result != FR_OK) {
        report_fatfs_error("unmount SD card after logger startup failure",
                           result);
    }
}

static int valid_time(const struct tm *time)
{
    return time->tm_year >= 100 && time->tm_year <= 199 &&
           time->tm_mon >= 0 && time->tm_mon <= 11 &&
           time->tm_mday >= 1 && time->tm_mday <= 31 &&
           time->tm_hour >= 0 && time->tm_hour <= 23 &&
           time->tm_min >= 0 && time->tm_min <= 59 &&
           time->tm_sec >= 0 && time->tm_sec <= 60;
}

static int same_date(const struct tm *left, const struct tm *right)
{
    return left->tm_year == right->tm_year &&
           left->tm_mon == right->tm_mon &&
           left->tm_mday == right->tm_mday;
}

static int open_new_log_file(const struct tm *time, FIL *file)
{
    for (unsigned int suffix = 0; suffix < 10000; ++suffix) {
        int length;
        if (suffix == 0) {
            length = snprintf(log_path, sizeof(log_path),
                              "0:/logs/%04d-%02d-%02d_%02d-%02d.log",
                              time->tm_year + 1900, time->tm_mon + 1,
                              time->tm_mday, time->tm_hour, time->tm_min);
        } else {
            length = snprintf(log_path, sizeof(log_path),
                              "0:/logs/%04d-%02d-%02d_%02d-%02d_%03u.log",
                              time->tm_year + 1900, time->tm_mon + 1,
                              time->tm_mday, time->tm_hour, time->tm_min,
                              suffix);
        }
        if (length < 0 || (size_t)length >= sizeof(log_path)) {
            printf("[ERROR] [logger] Log file path is too long\n");
            return -1;
        }

        FRESULT result = f_open(file, log_path, FA_CREATE_NEW | FA_WRITE);
        if (result == FR_EXIST) {
            continue;
        }
        if (result != FR_OK) {
            report_fatfs_error("create log file", result);
            return -1;
        }

        log_file_size = 0;
        log_file_date = *time;
        has_log_file = 1;
        return 0;
    }

    printf("[ERROR] [logger] No unique log filename is available\n");
    return -1;
}

static void write_log_bytes(const char *line, size_t length)
{
    if (!logger_active || length == 0) {
        return;
    }

    if (!has_log_time) {
        return;
    }
    time_t epoch = log_epoch +
                   (time_t)((time_us_64() - log_epoch_anchor_us) / 1000000u);
    struct tm now;
    if (gmtime_r(&epoch, &now) == NULL || !valid_time(&now)) {
        printf("[ERROR] [logger] NTP timestamp is outside the supported range\n");
        return;
    }

    size_t offset = 0;
    while (offset < length) {
        FIL file;
        FRESULT result;
        int new_file = !has_log_file || !same_date(&now, &log_file_date);
        if (!new_file) {
            result = f_open(&file, log_path, FA_OPEN_APPEND | FA_WRITE);
            if (result == FR_NO_FILE) {
                new_file = 1;
            } else if (result != FR_OK) {
                report_fatfs_error("open log file", result);
                return;
            } else {
                log_file_size = f_size(&file);
                if (log_file_size >= LOG_FILE_LIMIT) {
                    result = f_close(&file);
                    if (result != FR_OK) {
                        report_fatfs_error("close full log file", result);
                        return;
                    }
                    new_file = 1;
                }
            }
        }

        if (new_file && open_new_log_file(&now, &file) != 0) {
            return;
        }

        size_t available = LOG_FILE_LIMIT - (size_t)log_file_size;
        size_t chunk_length = length - offset;
        if (chunk_length > available) {
            chunk_length = available;
        }

        UINT bytes_written = 0;
        result = f_write(&file, line + offset, (UINT)chunk_length,
                         &bytes_written);
        log_file_size += bytes_written;
        if (result != FR_OK || bytes_written != chunk_length) {
            printf("[ERROR] [logger] Write log line failed (%d), wrote %u of %u bytes\n",
                   result, (unsigned int)bytes_written,
                   (unsigned int)chunk_length);
        }

        result = f_close(&file);
        if (result != FR_OK) {
            report_fatfs_error("close log file", result);
        }
        if (result != FR_OK || bytes_written != chunk_length) {
            return;
        }

        offset += chunk_length;
    }
}

static void flush_pending_logs(void)
{
    if (!has_log_time) {
        return;
    }
    size_t start = 0;
    while (start < pending_logs_length) {
        size_t end = start;
        while (end < pending_logs_length && pending_logs[end] != '\n') {
            ++end;
        }
        if (end < pending_logs_length) {
            ++end;
        }
        write_log_bytes(pending_logs + start, end - start);
        start = end;
    }
    pending_logs_length = 0;
}

static void buffer_pending_log(const char *message, size_t length)
{
    if (length <= sizeof(pending_logs) - pending_logs_length) {
        memcpy(pending_logs + pending_logs_length, message, length);
        pending_logs_length += length;
    } else {
        printf("[ERROR] [logger] Pre-time log buffer is full\n");
    }
}

static int parse_cached_epoch(const char *contents, time_t *epoch)
{
    static const char prefix[] = "{\"ntp_epoch\":";
    if (strncmp(contents, prefix, sizeof(prefix) - 1) != 0) {
        return -1;
    }

    const char *number = contents + sizeof(prefix) - 1;
    if (*number < '0' || *number > '9' ||
        (*number == '0' && number[1] >= '0' && number[1] <= '9')) {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    long long parsed = strtoll(number, &end, 10);
    if (errno == ERANGE || end == number || parsed <= 0 ||
        (time_t)parsed != parsed) {
        return -1;
    }
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') {
        ++end;
    }
    if (*end++ != '}') {
        return -1;
    }
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') {
        ++end;
    }
    if (*end != '\0') {
        return -1;
    }

    *epoch = (time_t)parsed;
    return 0;
}

static void load_cached_ntp_time(void)
{
    FIL file;
    FRESULT result = f_open(&file, CACHED_TIME_PATH, FA_READ);
    if (result == FR_NO_FILE) {
        return;
    }
    if (result != FR_OK) {
        report_fatfs_error("open cached NTP time", result);
        return;
    }

    FSIZE_t size = f_size(&file);
    char contents[CACHED_TIME_CAPACITY];
    if (size == 0 || size >= sizeof(contents)) {
        printf("[ERROR] [logger] Cached NTP time has an invalid file size\n");
        result = f_close(&file);
        if (result != FR_OK) {
            report_fatfs_error("close cached NTP time", result);
        }
        return;
    }

    UINT bytes_read = 0;
    result = f_read(&file, contents, (UINT)size, &bytes_read);
    FRESULT close_result = f_close(&file);
    if (result != FR_OK) {
        report_fatfs_error("read cached NTP time", result);
        if (close_result != FR_OK) {
            report_fatfs_error("close cached NTP time", close_result);
        }
        return;
    }
    if (bytes_read != size) {
        printf("[ERROR] [logger] Cached NTP time was read incompletely\n");
        if (close_result != FR_OK) {
            report_fatfs_error("close cached NTP time", close_result);
        }
        return;
    }
    if (close_result != FR_OK) {
        report_fatfs_error("close cached NTP time", close_result);
        return;
    }
    contents[bytes_read] = '\0';

    time_t epoch;
    struct tm converted;
    if (parse_cached_epoch(contents, &epoch) != 0 ||
        gmtime_r(&epoch, &converted) == NULL || !valid_time(&converted)) {
        printf("[ERROR] [logger] Cached NTP time is invalid\n");
        return;
    }

    log_epoch = epoch;
    log_epoch_anchor_us = time_us_64();
    has_log_time = 1;
    printf("[INFO ] [logger] Loaded cached NTP time\n");
}

int log_set_ntp_time(time_t epoch)
{
    struct tm converted;
    if (epoch <= 0 || gmtime_r(&epoch, &converted) == NULL ||
        !valid_time(&converted)) {
        printf("[ERROR] [logger] Refusing invalid NTP timestamp\n");
        return -1;
    }

    log_epoch = epoch;
    log_epoch_anchor_us = time_us_64();
    has_log_time = 1;

    if (!logger_active) {
        return 0;
    }

    char contents[CACHED_TIME_CAPACITY];
    int length = snprintf(contents, sizeof(contents),
                          "{\"ntp_epoch\":%lld}\n", (long long)epoch);
    if (length < 0 || (size_t)length >= sizeof(contents)) {
        printf("[ERROR] [logger] Could not format cached NTP time\n");
        flush_pending_logs();
        return -1;
    }

    FIL file;
    FRESULT result = f_open(&file, CACHED_TIME_PATH,
                            FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK) {
        report_fatfs_error("create cached NTP time", result);
        flush_pending_logs();
        return -1;
    }

    UINT bytes_written = 0;
    result = f_write(&file, contents, (UINT)length, &bytes_written);
    int success = result == FR_OK && bytes_written == (UINT)length;
    if (!success) {
        printf("[ERROR] [logger] Write cached NTP time failed (%d), wrote %u of %u bytes\n",
               result, (unsigned int)bytes_written, (unsigned int)length);
    }
    if (result == FR_OK) {
        result = f_sync(&file);
        if (result != FR_OK) {
            report_fatfs_error("sync cached NTP time", result);
            success = 0;
        }
    }
    result = f_close(&file);
    if (result != FR_OK) {
        report_fatfs_error("close cached NTP time", result);
        success = 0;
    }

    flush_pending_logs();
    return success ? 0 : -1;
}

void log_write(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);

    va_list console_arguments;
    va_copy(console_arguments, arguments);
    vprintf(format, console_arguments);
    va_end(console_arguments);

    va_list size_arguments;
    va_copy(size_arguments, arguments);
    int formatted_length = vsnprintf(NULL, 0, format, size_arguments);
    va_end(size_arguments);
    if (formatted_length < 0) {
        va_end(arguments);
        printf("[ERROR] [logger] Could not format log message\n");
        return;
    }

    size_t length = (size_t)formatted_length;
    char stack_buffer[256];
    char *message = length < sizeof(stack_buffer)
                        ? stack_buffer
                        : (char *)malloc(length + 1);
    if (message == NULL) {
        va_end(arguments);
        printf("[ERROR] [logger] Could not allocate log message buffer\n");
        return;
    }

    vsnprintf(message, length + 1, format, arguments);
    va_end(arguments);

    if (logger_active && has_log_time) {
        write_log_bytes(message, length);
    } else if (logger_active || !startup_attempted) {
        buffer_pending_log(message, length);
    }

    if (message != stack_buffer) {
        free(message);
    }
}

int log_start(void)
{
    startup_attempted = 1;

    sd_card_t *card = sd_get_by_num(0);
    if (card == NULL) {
        printf("[ERROR] [logger] No SD card is configured\n");
        pending_logs_length = 0;
        return -1;
    }

    FRESULT result = f_mount(&card->fatfs, card->pcName, 1);
    if (result != FR_OK) {
        report_fatfs_error("mount SD card", result);
        pending_logs_length = 0;
        return -1;
    }

    FILINFO info;
    result = f_stat("0:/logs", &info);
    if (result == FR_NO_FILE || result == FR_NO_PATH) {
        result = f_mkdir("0:/logs");
    } else if (result == FR_OK && !(info.fattrib & AM_DIR)) {
        printf("[ERROR] [logger] logs exists but is not a directory\n");
        unmount_after_start_failure(card->pcName);
        pending_logs_length = 0;
        return -1;
    }
    if (result != FR_OK && result != FR_EXIST) {
        report_fatfs_error("create logs directory", result);
        unmount_after_start_failure(card->pcName);
        pending_logs_length = 0;
        return -1;
    }

    logger_active = 1;
    load_cached_ntp_time();
    flush_pending_logs();
    return 0;
}

int log_is_active(void)
{
    return logger_active;
}
