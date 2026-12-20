#include "stdio.h"
#include "pico/stdlib.h"
#include "haw/MPU6050.h"
#include "log.h"

#define SENSOR_SDA_PIN 14
#define SENSOR_SCL_PIN 15

int main()
{
    stdio_init_all();

    // Setup I2C properly
    gpio_init(SENSOR_SDA_PIN);
    gpio_init(SENSOR_SCL_PIN);
    gpio_set_function(SENSOR_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(SENSOR_SCL_PIN, GPIO_FUNC_I2C);
    // Don't forget the pull ups! | Or use external ones
    gpio_pull_up(SENSOR_SDA_PIN);
    gpio_pull_up(SENSOR_SCL_PIN);

    i2c_init(i2c1, 100 * 1000); // 400kHz
    // Pass in the I2C driver (Important for dual-core operations). The second parameter is the address,
    // which can change if you connect pin A0 to GND or to VCC.
    // mpu6050_t mpu6050 = mpu6050_init(i2c_default, MPU6050_ADDRESS_A0_VCC);
    mpu6050_t mpu6050 = mpu6050_init(i2c1, MPU6050_ADDRESS_A0_GND);

    // Check if the MPU6050 can initialize
    if (mpu6050_begin(&mpu6050)==1)
    {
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
    }
    else
    {
        LOG_ERROR("Initialize result: %d", mpu6050_begin(&mpu6050));
        LOG_ERROR("MPU6050 could not be initialized. Make sure you've entered the correct address. And double check your connections.");
        while (1)
        {
            // Endless loop
            
            sleep_ms(500);
        }
    }

    while (1)
    {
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
        sleep_ms(2000);
    }

    return 0;
}