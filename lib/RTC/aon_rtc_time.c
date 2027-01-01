#include "aon_rtc_time.h"

#include "log.h"
#include "pico/aon_timer.h"
#include "pico/low_power.h"

#ifndef AWAKE_TIME_MS
#define AWAKE_TIME_MS 10000
#endif

#define SLEEP_TIME_MIN_MS 1000u

static uint32_t __persistent_data(run_count);
static bool __persistent_data(aon_timer_started);
static bool __persistent_data(aon_wall_clock_valid);
static bool __persistent_data(gallery_mode_pending);

bool rtc_set_system_time_from_ntp(time_t epoch)
{
    struct timespec ntp_time = {
        .tv_sec = epoch,
        .tv_nsec = 0,
    };
    bool success = aon_timer_is_running()
        ? aon_timer_set_time(&ntp_time)
        : aon_timer_start(&ntp_time);
    if (!success) {
        LOG_ERROR("Failed to set AON timer from NTP time");
        return false;
    }

    aon_timer_started = true;
    aon_wall_clock_valid = true;
    LOG_INFO("AON timer set from NTP epoch %lld", (long long)epoch);
    return true;
}

bool rtc_get_system_time(time_t *epoch)
{
    if (epoch == NULL || !aon_wall_clock_valid || !aon_timer_is_running()) {
        return false;
    }

    struct timespec current_time;
    if (!aon_timer_get_time(&current_time)) {
        LOG_ERROR("Failed to read AON wall clock");
        return false;
    }

    *epoch = current_time.tv_sec;
    return true;
}

void rtc_timer_set(uint32_t sleep_duration_ms)
{
    if (sleep_duration_ms < SLEEP_TIME_MIN_MS) {
        sleep_duration_ms = SLEEP_TIME_MIN_MS;
    }

    LOG_INFO("Current time: %llu", (unsigned long long)aon_timer_get_absolute_time());
    if (!aon_timer_started) {
        if (!aon_timer_is_running() && !low_power_start_aon_timer()) {
            LOG_ERROR("Failed to start AON timer");
            return;
        }
        aon_timer_started = true;
    }
#if AWAKE_TIME_MS < 10000
    LOG_INFO("Waiting a bit to allow debugger to attach");
    sleep_ms(10000 - AWAKE_TIME_MS);
#endif

    LOG_INFO("Wake up, test run: %u", run_count++);
    LOG_INFO("Awake for %dms", AWAKE_TIME_MS);
    sleep_ms(AWAKE_TIME_MS);

    LOG_INFO("Low power for %ums", (unsigned int)sleep_duration_ms);
    int rc = low_power_pstate_for_ms(sleep_duration_ms, NULL, NULL);
    LOG_ERROR("low_power_pstate_for_ms returned error %d", rc);
    hard_assert(false);
}

void rtc_set_gallery_mode(void)
{
    gallery_mode_pending = true;
    LOG_INFO("Gallery mode set: next boot will skip setup");
}

bool rtc_is_gallery_wake(void)
{
    if (!gallery_mode_pending) {
        return false;
    }
    gallery_mode_pending = false;
    LOG_INFO("Gallery wake detected");
    return true;
}
