
#ifndef LOG_H
#define LOG_H

#include "stdio.h"
#include "string.h"
// Default log level if not specified by compiler
#ifndef LOG_LEVEL
#define LOG_LEVEL 3
#endif

static inline const char *log_source_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

#define LOG_ERROR(fmt, ...) \
    do { \
        if (LOG_LEVEL >= 1) \
            printf("[ERROR] [%s:%d %s] " fmt "\n", log_source_name(__FILE__), __LINE__, __func__, ##__VA_ARGS__); \
    } while (0)

#define LOG_INFO(fmt, ...) \
    do { \
        if (LOG_LEVEL >= 2) \
            printf("[INFO ] [%s:%d %s] " fmt "\n", log_source_name(__FILE__), __LINE__, __func__, ##__VA_ARGS__); \
    } while (0)

#define LOG_DEBUG(fmt, ...) \
    do { \
        if (LOG_LEVEL >= 3) \
            printf("[DEBUG] [%s:%d %s] " fmt "\n", log_source_name(__FILE__), __LINE__, __func__, ##__VA_ARGS__); \
    } while (0)

#endif
