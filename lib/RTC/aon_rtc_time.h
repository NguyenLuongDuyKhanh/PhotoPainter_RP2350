#ifndef AON_RTC_TIME_H
#define AON_RTC_TIME_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

bool rtc_set_system_time_from_ntp(time_t epoch);

/**
 * Read the current AON epoch only when it has been set by NTP.
 * Returns false if the AON clock is not a valid wall clock.
 */
bool rtc_get_system_time(time_t *epoch);

/**
 * Enter P-state low-power sleep for sleep_duration_ms milliseconds, then wake
 * the device.  Values below 1000 ms are treated as 1000 ms.  The caller must
 * disable the watchdog before calling.
 *
 * Call rtc_set_gallery_mode() before this function to have the next boot skip
 * the Wi-Fi / NTP / OTA setup flow and go straight to gallery refresh.
 */
void rtc_timer_set(uint32_t sleep_duration_ms);

/**
 * Mark the device as being in gallery cycling mode before entering P-state
 * sleep.  The flag persists through the sleep cycle.
 */
void rtc_set_gallery_mode(void);

/**
 * Return true if this boot is a gallery-mode AON wake (set by the previous
 * call to rtc_set_gallery_mode()).  Clears the flag so a hard reset or power
 * cycle does not inherit it.
 */
bool rtc_is_gallery_wake(void);

#endif
