#include "EPD_Test.h"   // Examples
#include "run_File.h"
#include "picow_ntp_client.h"
#include "led.h"
#include "waveshare_PCF85063.h" // RTC
#include "aon_rtc_time.h"
#include "DEV_Config.h"
#include "haw/mpu6050_app.h"
#include "json_sample.h"
#include "ap_scan/wifi_ap_scan.h"
#include "wifi_ap_setup_display.h"
#include "lvgl_clock.h"
#include "ota_update.h"

#include <time.h>
#include "log.h"
#include "boot/bootrom_constants.h"
#include "pico/bootrom.h"
extern const char *fileList;
extern char pathName[];

#define enChargingRtc 0
// inline constexpr uint8_t SPI_READ_ERROR_OFR        = 1 << 3; ///< Out of Range
//inline constexpr uint8_t 
#define NTP_CLOCK_HOLD_MS  60*1000

/*
Mode 0: Automatically get pic folder names and sort them
Mode 1: Automatically get pic folder names but not sorted
Mode 2: pic folder name is not automatically obtained, users need to create fileList.txt file and write the picture name in TF card by themselves
*/
#define Mode 0


float measureVBAT(void)
{
    float Voltage=0.0;
    const float conversion_factor = 3.3f / (1 << 12);
    uint16_t result = adc_read();
    Voltage = result * conversion_factor * 3;
    LOG_INFO("Raw value: 0x%03x, voltage: %f V", result, Voltage);
    return Voltage;
}

static void chargeState_callback(uint gpio, uint32_t events)
{
    // Unused parameters, provided to match the callback signature
    (void)gpio;
    (void)events;

    if(DEV_Digital_Read(VBUS)) {
        if(!DEV_Digital_Read(CHARGE_STATE)) {  // is charging
            ledCharging();
        }
        else {  // charge complete
            ledCharged();
        }
    }
}

static void show_wifi_ap_setup(const char *ssid, const char *password,
                               const char *ip_address)
{
    if (!display_wifi_ap_setup(ssid, password, ip_address)) {
        LOG_ERROR("Failed to display Wi-Fi access-point instructions");
    }
}

void run_display(Time_data Time, Time_data alarmTime, char hasCard)
{
    if(hasCard) {
        setFilePath();
        EPD_7in3f_display_BMP(pathName, measureVBAT());   // display bmp
    }
    else {
        // EPD_7in3f_display(measureVBAT());
    }

    PCF85063_clear_alarm_flag();    // clear RTC alarm flag
    rtcRunAlarm(Time, alarmTime);  // RTC run alarm
}

bool ntp_get_time(const char *ssid, const char *password, time_t *result) {
    if (ssid && password) {
        return run_ntp_test_with_credentials(ssid, password, result);
    } else {
        return run_ntp_test(result);
    }
}

static void confirm_flash_update_boot(void)
{
    if (rom_get_last_boot_type() != BOOT_TYPE_FLASH_UPDATE) {
        return;
    }

    uint8_t workarea[4 * 1024] __attribute__((aligned(4)));
    int result = rom_explicit_buy(workarea, sizeof(workarea));
    if (result != BOOTROM_OK) {
        LOG_ERROR("Unable to confirm OTA firmware image (%d)", result);
    } else {
        LOG_INFO("OTA firmware image passed early startup checks");
    }
}

int main(void)
{
    Time_data Time = {2024-2000, 3, 31, 0, 0, 0};
    Time_data alarmTime = Time;
    // alarmTime.seconds += 10;
    alarmTime.minutes += 3;
    // alarmTime.hours +=1;

  
    if(DEV_Module_Init() != 0) {  // DEV init
        return -1;
    }
    confirm_flash_update_boot();
    PCF85063_init();    // RTC init
    char isCard = !sdTest();
    if (log_start() != 0) {
        LOG_ERROR("SD card logging is unavailable");
    }
    printf("Firmware version: %s\n", FIRMWARE_VERSION);
    LOG_INFO("Firmware version: %s", FIRMWARE_VERSION);
    LOG_INFO("Init...");

    /* --- Gallery wake fast-path ---
     * If the previous cycle set gallery mode before sleeping, skip Wi-Fi
     * provisioning, NTP, OTA, and the clock display entirely.  Just reload
     * the file list so scanFileNum is valid, refresh the next photo, and
     * go back to sleep.
     */
    if (rtc_is_gallery_wake()) {
        LOG_INFO("Gallery wake: skipping setup, refreshing next photo");
        if (isCard) {
            if (Mode == 0) {
                sdScanDir();
                file_sort();
            } else if (Mode == 1) {
                sdScanDir();
            } else {
                file_cat();
            }
        }
        DEV_Delay_ms(1000);
        rtcRunAlarm(Time, alarmTime);
        gpio_set_irq_enabled_with_callback(CHARGE_STATE,
            GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true,
            chargeState_callback);
        run_display(Time, alarmTime, isCard);
        /* updatePathIndex() is called inside EPD_7in3f_display_BMP(); do not
         * call it again here. */
        watchdog_disable();
        LOG_INFO("Gallery wake: watchdog disabled, sleeping again");
        uint32_t sleep_s = config_get_sleep_interval_s();
        LOG_INFO("Gallery sleep interval: %u s", (unsigned int)sleep_s);
        rtc_set_gallery_mode();
        rtc_timer_set(sleep_s * 1000u);
        powerOff();
        return 0;
    }

    char selected_ssid[33];
    char selected_password[65];
    bool update_requested = false;
    bool selected_wifi =
        wifi_ap_scan_wait_for_client(selected_ssid, sizeof(selected_ssid),
                                     selected_password, sizeof(selected_password),
                                     &update_requested,
                                     show_wifi_ap_setup);

    LOG_DEBUG("Successfully test log main() start");

    //watchdog_enable(8*1000, 1);    // 8s
    DEV_Delay_ms(1000);
    rtcRunAlarm(Time, alarmTime);  // RTC run alarm
    gpio_set_irq_enabled_with_callback(CHARGE_STATE, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true, chargeState_callback);
    /*
    if(measureVBAT() < 3.1) {   // battery power is low
        LOG_INFO("low power ...");
        PCF85063_alarm_Time_Disable();
        ledLowPower();  // LED flash for Low power
        powerOff(); // BAT off
        return 0;
    }
    else {
        LOG_INFO("work ...");
        ledPowerOn();
    }
    */
    mpu6050_run_startup_diagnostics(RTC_I2C_PORT);
    time_t ntp_epoch;
    if (ntp_get_time(selected_wifi ? selected_ssid : NULL,
                     selected_wifi ? selected_password : NULL, &ntp_epoch)) {
        rtc_set_system_time_from_ntp(ntp_epoch);
        if (log_set_ntp_time(ntp_epoch) != 0) {
            LOG_ERROR("Failed to persist the NTP time cache");
        }
        if (update_requested && selected_wifi) {
            ota_update_result_t update_result =
                ota_update_run(selected_ssid, selected_password, ntp_epoch);
            if (update_result == OTA_UPDATE_FAILED) {
                LOG_ERROR("OTA update failed; continuing normal startup");
            } else if (update_result == OTA_UPDATE_CURRENT) {
                LOG_INFO("Firmware is already up to date");
            }
        }
        if (display_ntp_clock(ntp_epoch)) {
            LOG_INFO("Holding NTP clock on e-paper for %u ms", NTP_CLOCK_HOLD_MS);
            sleep_ms(NTP_CLOCK_HOLD_MS);
        }
    } else if (update_requested) {
        LOG_ERROR("OTA update skipped because NTP time is unavailable");
    }
    if(isCard)
    {
        if(Mode == 0)
        {
            sdScanDir();
            file_sort();
        }
        if(Mode == 1)
        {
            sdScanDir();
        }
        if(Mode == 2)
        {
            file_cat();
        }
        
    }
    run_display(Time, alarmTime, isCard);
    /* updatePathIndex() is called inside EPD_7in3f_display_BMP(); do not
     * call it again here. */

    watchdog_disable();
    LOG_INFO("watch dog disabled and power off ...");
    uint32_t sleep_s = config_get_sleep_interval_s();
    LOG_INFO("Gallery sleep interval: %u s", (unsigned int)sleep_s);
    rtc_set_gallery_mode();
    rtc_timer_set(sleep_s * 1000u);
    powerOff(); // BAT off

    return 0;
}
