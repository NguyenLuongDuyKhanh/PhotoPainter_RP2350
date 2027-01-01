#include "haw/mpu6050_app.h"

#include "haw/MPU6050.h"
#include "log.h"

void mpu6050_run_startup_diagnostics(i2c_inst_t *i2c_instance)
{
    mpu6050_t mpu6050 = mpu6050_init(i2c_instance, MPU6050_ADDRESS_A0_GND);
    if (!mpu6050_begin(&mpu6050)) {
        LOG_ERROR("MPU6050 initialization failed");
        return;
    }

    mpu6050_set_scale(&mpu6050, MPU6050_SCALE_2000DPS);
    mpu6050_set_range(&mpu6050, MPU6050_RANGE_16G);

    mpu6050_set_temperature_measuring(&mpu6050, true);
    mpu6050_set_gyroscope_measuring(&mpu6050, true);
    mpu6050_set_accelerometer_measuring(&mpu6050, true);

    mpu6050_set_int_free_fall(&mpu6050, false);
    mpu6050_set_int_motion(&mpu6050, false);
    mpu6050_set_int_zero_motion(&mpu6050, false);

    mpu6050_set_motion_detection_threshold(&mpu6050, 2);
    mpu6050_set_motion_detection_duration(&mpu6050, 5);
    mpu6050_set_zero_motion_detection_threshold(&mpu6050, 4);
    mpu6050_set_zero_motion_detection_duration(&mpu6050, 2);

    mpu6050_event(&mpu6050);

    mpu6050_vectorf_t *accel = mpu6050_get_accelerometer(&mpu6050);
    mpu6050_vectorf_t *gyro = mpu6050_get_gyroscope(&mpu6050);
    mpu6050_activity_t *activities = mpu6050_read_activities(&mpu6050);
    float tempC = mpu6050_get_temperature_c(&mpu6050);
    float tempF = mpu6050_get_temperature_f(&mpu6050);

    LOG_DEBUG("Accelerometer: %f, %f, %f - Gyroscope: %f, %f, %f - Temperature: %f°C - Temperature: %f°F",
              accel->x, accel->y, accel->z, gyro->x, gyro->y, gyro->z, tempC, tempF);
    LOG_DEBUG("Overflow: %d - Freefall: %d - Inactivity: %d, Activity: %d, DataReady: %d",
              activities->isOverflow,
              activities->isFreefall,
              activities->isInactivity,
              activities->isActivity,
              activities->isDataReady);
    LOG_DEBUG("PosX: %d - NegX: %d -- PosY: %d - NegY: %d -- PosZ: %d - NegZ: %d",
              activities->isPosActivityOnX,
              activities->isNegActivityOnX,
              activities->isPosActivityOnY,
              activities->isNegActivityOnY,
              activities->isPosActivityOnZ,
              activities->isNegActivityOnZ);

    if (!mpu6050_set_sleep_enabled(&mpu6050, true)) {
        LOG_ERROR("Failed to put MPU6050 into sleep mode");
    }
}
