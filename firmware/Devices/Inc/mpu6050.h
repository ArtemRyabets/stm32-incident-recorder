#ifndef DEVICES_MPU6050_H_
#define DEVICES_MPU6050_H_

#include <stdint.h>
#include "bus_if.h"

#define MPU6050_I2C_ADDR_DEFAULT 0x68U
#define MPU6050_REG_ACCEL_CONFIG 0x1CU
#define MPU6050_REG_ACCEL_XOUT_H 0x3BU
#define MPU6050_REG_PWR_MGMT_1   0x6BU
#define MPU6050_REG_WHO_AM_I     0x75U
#define MPU6050_WHO_AM_I_EXPECTED 0x68U
#define MPU6050_LSB_PER_G_2G     16384

typedef struct {
  const i2c_bus_t *bus;
  uint8_t addr7;
} mpu6050_t;

typedef struct {
  int16_t ax;
  int16_t ay;
  int16_t az;
} mpu6050_raw_t;

typedef struct {
  int32_t ax_mg;
  int32_t ay_mg;
  int32_t az_mg;
  uint32_t mag_mg;
} mpu6050_mg_t;

bus_status_t mpu6050_init(mpu6050_t *dev, const i2c_bus_t *bus, uint8_t addr7, uint8_t *out_who_am_i);
bus_status_t mpu6050_read_who_am_i(const mpu6050_t *dev, uint8_t *out_id);
bus_status_t mpu6050_read_accel_raw(const mpu6050_t *dev, mpu6050_raw_t *out);
void mpu6050_parse_raw_bytes(const uint8_t buf[6], mpu6050_raw_t *out);
void mpu6050_raw_to_mg(const mpu6050_raw_t *raw, mpu6050_mg_t *out);

#endif /* DEVICES_MPU6050_H_ */