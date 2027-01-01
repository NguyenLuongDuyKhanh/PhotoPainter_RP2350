#ifndef AON_RTC_TIME_H
#define AON_RTC_TIME_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

bool rtc_set_system_time_from_ntp(time_t epoch);

/**
 * Enter P-state low-power sleep for sleep_duration_ms milliseconds, then wake
 * the device.  Values below 1000 ms are treated as 1000 ms.  The caller must
 * disable the watchdog before calling.
 */
void rtc_timer_set(uint32_t sleep_duration_ms);

#endif
