#include "EPD_Test.h"   // Examples
#include "run_File.h"
#include "picow_ntp_client.h"
#include "led.h"
#include "waveshare_PCF85063.h" // RTC
#include "DEV_Config.h"
#include "haw/MPU6050.h"
#include "json_sample.h"
#include "ap_scan/wifi_ap_scan.h"

#include <time.h>
#include "log.h"
#include "pico/low_power.h"
#include "pico/aon_timer.h"
extern const char *fileList;
extern char pathName[];

#define enChargingRtc 0

// How long to wait
#ifndef AWAKE_TIME_MS
#define AWAKE_TIME_MS 10000
#endif
#ifndef SLEEP_TIME_MS
#define SLEEP_TIME_MS 10000
#endif

#define SLEEP_TIME_1MINUTE_MS 60*1000
#define SLEEP_TIME_15MINUTE_MS 15*60*1000

static uint32_t __persistent_data(run_count);
static bool __persistent_data(aon_timer_started);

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

void timer_set() {
    // Must start the aon timer if needed
    LOG_INFO("Current time: %llu", aon_timer_get_absolute_time());
    if (!aon_timer_started) {
        low_power_start_aon_timer_at_time_ms(1776858754000);
        aon_timer_started = true;
    }
#if AWAKE_TIME_MS < 10000
    // pause for at least 10s to allow the debugger to attach on power up to allow the device to be re-programmed
    LOG_INFO("Waiting a bit to allow debugger to attach");
    sleep_ms(10000 - AWAKE_TIME_MS);
#endif
    //hard_assert(status_led_init());
    //status_led_set_state(true);

    // Scratch register survives power down
    LOG_INFO("Wake up, test run: %u", run_count++);

    // Stay awake for a few seconds
    LOG_INFO("Awake for %dms", AWAKE_TIME_MS);
    sleep_ms(AWAKE_TIME_MS);

    // power off
    LOG_INFO("Low power for %dms", SLEEP_TIME_1MINUTE_MS);
    //status_led_set_state(false);
    int rc = low_power_pstate_for_ms(SLEEP_TIME_1MINUTE_MS, NULL, NULL);
    //status_led_set_state(true);
    LOG_ERROR("low_power_pstate_for_ms returned error %d", rc);
    hard_assert(false); // should never get here!
}

void ntp_get_time(const char *ssid, const char *password) {
    if (ssid && password) {
        run_ntp_test_with_credentials(ssid, password);
    } else {
        run_ntp_test();
    }
}

int main(void)
{
    Time_data Time = {2024-2000, 3, 31, 0, 0, 0};
    Time_data alarmTime = Time;
    // alarmTime.seconds += 10;
    alarmTime.minutes += 3;
    // alarmTime.hours +=1;
    char isCard = 0;
  
    LOG_INFO("Init...");
    if(DEV_Module_Init() != 0) {  // DEV init
        return -1;
    }
    char selected_ssid[33];
    char selected_password[65];
    bool selected_wifi =
        wifi_ap_scan_wait_for_client(selected_ssid, sizeof(selected_ssid),
                                     selected_password, sizeof(selected_password));

    LOG_DEBUG("Successfully test log main() start");

    //watchdog_enable(8*1000, 1);    // 8s
    DEV_Delay_ms(1000);
    PCF85063_init();    // RTC init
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
    mpu6050_t mpu6050 = mpu6050_init(RTC_I2C_PORT, MPU6050_ADDRESS_A0_GND);
if (!mpu6050_begin(&mpu6050)) {
    LOG_ERROR("MPU6050 not found");
    // Handle the initialization failure.
}else{
    // Set scale of gyroscope
        mpu6050_set_scale(&mpu6050, MPU6050_SCALE_2000DPS);
        // Set range of accelerometer
        mpu6050_set_range(&mpu6050, MPU6050_RANGE_16G);

        // Enable temperature, gyroscope and accelerometer readings
        mpu6050_set_temperature_measuring(&mpu6050, true);
        mpu6050_set_gyroscope_measuring(&mpu6050, true);
        mpu6050_set_accelerometer_measuring(&mpu6050, true);

        // Enable free fall, motion and zero motion interrupt flags
        mpu6050_set_int_free_fall(&mpu6050, false);
        mpu6050_set_int_motion(&mpu6050, false);
        mpu6050_set_int_zero_motion(&mpu6050, false);

        // Set motion detection threshold and duration
        mpu6050_set_motion_detection_threshold(&mpu6050, 2);
        mpu6050_set_motion_detection_duration(&mpu6050, 5);

        // Set zero motion detection threshold and duration
        mpu6050_set_zero_motion_detection_threshold(&mpu6050, 4);
        mpu6050_set_zero_motion_detection_duration(&mpu6050, 2);

        // Fetch all data from the sensor | I2C is only used here
        mpu6050_event(&mpu6050);

        // Pointers to float vectors with all the results
        mpu6050_vectorf_t *accel = mpu6050_get_accelerometer(&mpu6050);
        mpu6050_vectorf_t *gyro = mpu6050_get_gyroscope(&mpu6050);

        // Activity struct holding all interrupt flags
        mpu6050_activity_t *activities = mpu6050_read_activities(&mpu6050);

        // Rough temperatures as float -- Keep in mind, this is not a temperature sensor!!!
        float tempC = mpu6050_get_temperature_c(&mpu6050);
        float tempF = mpu6050_get_temperature_f(&mpu6050);

        // Print all the measurements
        LOG_DEBUG("Accelerometer: %f, %f, %f - Gyroscope: %f, %f, %f - Temperature: %f°C - Temperature: %f°F", accel->x, accel->y, accel->z, gyro->x, gyro->y, gyro->z, tempC, tempF);

        // Print all motion interrupt flags
        LOG_DEBUG("Overflow: %d - Freefall: %d - Inactivity: %d, Activity: %d, DataReady: %d",
               activities->isOverflow,
               activities->isFreefall,
               activities->isInactivity,
               activities->isActivity,
               activities->isDataReady);

        // Print all motion detect interrupt flags
        LOG_DEBUG("PosX: %d - NegX: %d -- PosY: %d - NegY: %d -- PosZ: %d - NegZ: %d",
               activities->isPosActivityOnX,
               activities->isNegActivityOnX,
               activities->isPosActivityOnY,
               activities->isNegActivityOnY,
               activities->isPosActivityOnZ,
               activities->isNegActivityOnZ);
        // sleep_ms(2000);
    }
    ntp_get_time(selected_wifi ? selected_ssid : NULL,
                 selected_wifi ? selected_password : NULL);
    if(!sdTest()) 
    {
        isCard = 1;
        if (create_sample_json_file() != 0) {
            LOG_ERROR("Failed to create sample JSON file on the SD card");
        }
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
    else 
    {
        isCard = 0;
    }

    run_display(Time, alarmTime, isCard);
    
    watchdog_disable();
    LOG_INFO("watch dog disabled and power off ...");
    timer_set();
    powerOff(); // BAT off

    return 0;
}
