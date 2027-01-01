## Power Management and Timers

### Low-power cycle

At the end of each startup cycle, the firmware calls `rtc_timer_set()` in `lib/RTC/aon_rtc_time.c`, which then calls the RP2350-specific `low_power_pstate_for_ms()` for the configured Gallery sleep interval. P-state powers down the running system; the AON timer wakes it after the interval and the firmware restarts from initialization.

`AWAKE_TIME_MS` defaults to 10,000 ms. Values below 10,000 ms still wait the remaining time to leave at least 10 seconds for a debugger to attach before entering low power.

If `low_power_pstate_for_ms()` returns instead of entering low power, the firmware logs `LOG_ERROR` and asserts. This is not a recoverable state; the assertion is intentional.

### AON timer

The RP2350 always-on (AON) timer persists through P-state sleep. The firmware uses it for two purposes:
1. **Wall clock:** After a successful NTP sync, `rtc_set_system_time_from_ntp()` sets the AON timer to the UTC Unix epoch. The clock screen converts to the display timezone.
2. **Relative delay:** When NTP has not been obtained, `rtc_timer_set()` starts the AON timer at zero (if not already running) to provide a valid baseline for the configured relative delay. Zero-based time is not a valid wall clock.

The AON start flag is stored as persistent data so a previously synchronized timer is not reset during a low-power wake cycle. Check the persistent flag before calling `rtc_set_system_time_from_ntp()` to avoid overwriting a valid wall clock with a stale NTP response.
The RTC module separately tracks whether the AON timer contains valid NTP wall
time; `rtc_get_system_time()` does not treat a zero-based sleep timer as a clock.

### PCF85063 RTC

The PCF85063 external RTC (`lib/RTC/waveshare_PCF85063.c`) is initialized at startup and used for alarm-driven wake in `rtcRunAlarm()`. The SD-card logger uses the cached NTP epoch from `configuration.json` (via `config_get_ntp_epoch()`) instead of reading the PCF85063 directly.

The RTC alarm is set in `run_display()` via `rtcRunAlarm(Time, alarmTime)`. The alarm flag is cleared with `PCF85063_clear_alarm_flag()` before resetting the alarm. Clear the flag before setting a new alarm to prevent an immediate re-trigger.

### Battery management

`measureVBAT()` in `main.c` reads the battery voltage from GPIO 29 (ADC) using a 3× voltage divider and a 3.3 V reference. The result is logged but currently only used for display (passed to `EPD_7in3f_display_BMP` for a low-battery indicator). The main power-off path uses `powerOff()`, which asserts `BAT_OFF` (GPIO 18).

The charge state interrupt (`chargeState_callback`) monitors `CHARGE_STATE` (GPIO 17) and `VBUS` (GPIO 24) to drive the charging and charged LED states. This runs as a GPIO interrupt; keep the callback short and do not call blocking functions from it.

### Watchdog

The watchdog is disabled via `watchdog_disable()` just before `rtc_timer_set()` and `powerOff()`. Do not enable the watchdog during the low-power entry sequence; an unexpected reset during P-state entry corrupts the low-power flow. If enabling the watchdog for other phases, ensure it is fed during all blocking operations (NTP retries, OTA download, SD writes) or disabled before the blocking call.
