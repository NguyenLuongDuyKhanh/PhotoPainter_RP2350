#ifndef AON_RTC_TIME_H
#define AON_RTC_TIME_H

#include <stdbool.h>
#include <time.h>

bool rtc_set_system_time_from_ntp(time_t epoch);
void rtc_timer_set(void);

#endif
