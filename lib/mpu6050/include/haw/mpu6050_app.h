#ifndef MPU6050_APP_H_
#define MPU6050_APP_H_

#include "hardware/i2c.h"

void mpu6050_run_startup_diagnostics(i2c_inst_t *i2c_instance);

#endif
