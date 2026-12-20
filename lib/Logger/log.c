#include "log.h"

#include "ff.h"
#include "hw_config.h"
#include "waveshare_PCF85063.h"

#include <stdlib.h>

#define LOG_FILE_LIMIT (8u * 1024u)
#define LOG_PATH_CAPACITY 80
#define PENDING_LOG_CAPACITY 2048

static char log_path[LOG_PATH_CAPACITY];
static char pending_logs[PENDING_LOG_CAPACITY];
static size_t pending_logs_length;
static FSIZE_t log_file_size;
static Time_data log_file_date;
static int startup_attempted;
static int logger_active;
static int has_log_file;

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

static int valid_time(const Time_data *time)
{
    return time->years <= 99 && time->months >= 1 && time->months <= 12 &&
           time->days >= 1 && time->days <= 31 && time->hours <= 23 &&
           time->minutes <= 59 && time->seconds <= 59;
}

static int same_date(const Time_data *left, const Time_data *right)
{
    return left->years == right->years && left->months == right->months &&
           left->days == right->days;
}

static int open_new_log_file(const Time_data *time, FIL *file)
{
    for (unsigned int suffix = 0; suffix < 10000; ++suffix) {
        int length;
        if (suffix == 0) {
            length = snprintf(log_path, sizeof(log_path),
                              "0:/logs/20%02u-%02u-%02u_%02u-%02u.log",
                              (unsigned int)time->years,
                              (unsigned int)time->months,
                              (unsigned int)time->days,
                              (unsigned int)time->hours,
                              (unsigned int)time->minutes);
        } else {
            length = snprintf(log_path, sizeof(log_path),
                              "0:/logs/20%02u-%02u-%02u_%02u-%02u_%03u.log",
                              (unsigned int)time->years,
                              (unsigned int)time->months,
                              (unsigned int)time->days,
                              (unsigned int)time->hours,
                              (unsigned int)time->minutes, suffix);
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

    Time_data now = PCF85063_GetTime();
    if (!valid_time(&now)) {
        printf("[ERROR] [logger] RTC returned an invalid date/time\n");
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

    if (logger_active) {
        write_log_bytes(message, length);
    } else if (!startup_attempted) {
        if (length <= sizeof(pending_logs) - pending_logs_length) {
            memcpy(pending_logs + pending_logs_length, message, length);
            pending_logs_length += length;
        } else {
            printf("[ERROR] [logger] Pre-start log buffer is full\n");
        }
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
    flush_pending_logs();
    return 0;
}

int log_is_active(void)
{
    return logger_active;
}
