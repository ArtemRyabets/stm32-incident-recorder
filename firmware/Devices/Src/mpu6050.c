#include "mpu6050.h"
#include <stddef.h>

static uint32_t isqrt_u64(uint64_t n)
{
  uint64_t x = n;
  uint64_t y = (x + 1ULL) >> 1;
  while (y < x)
  {
    x = y;
    y = (x + (n / x)) >> 1;
  }
  return (uint32_t)x;
}

static int32_t raw_axis_to_mg(int16_t v)
{
  int32_t scaled = (int32_t)v * 1000;
  if (scaled >= 0)
  {
    return (scaled + (MPU6050_LSB_PER_G_2G / 2)) / MPU6050_LSB_PER_G_2G;
  }
  return (scaled - (MPU6050_LSB_PER_G_2G / 2)) / MPU6050_LSB_PER_G_2G;
}

bus_status_t mpu6050_read_who_am_i(const mpu6050_t *dev, uint8_t *out_id)
{
  if (dev == NULL || dev->bus == NULL || dev->bus->mem_read == NULL || out_id == NULL)
  {
    return BUS_ERR_PARAM;
  }
  return dev->bus->mem_read(dev->bus->ctx, dev->addr7, MPU6050_REG_WHO_AM_I, out_id, 1U);
}

bus_status_t mpu6050_init(mpu6050_t *dev, const i2c_bus_t *bus, uint8_t addr7, uint8_t *out_who_am_i)
{
  if (dev == NULL || bus == NULL || bus->mem_read == NULL || bus->mem_write == NULL)
  {
    return BUS_ERR_PARAM;
  }

  dev->bus = bus;
  dev->addr7 = addr7;

  uint8_t id = 0U;
  bus_status_t st = mpu6050_read_who_am_i(dev, &id);
  if (out_who_am_i != NULL)
  {
    *out_who_am_i = id;
  }
  if (st != BUS_OK)
  {
    return st;
  }
  if (id != MPU6050_WHO_AM_I_EXPECTED)
  {
    return BUS_ERR_IO;
  }

  uint8_t zero = 0x00U;
  st = dev->bus->mem_write(dev->bus->ctx, dev->addr7, MPU6050_REG_PWR_MGMT_1, &zero, 1U);
  if (st != BUS_OK)
  {
    return st;
  }
  return dev->bus->mem_write(dev->bus->ctx, dev->addr7, MPU6050_REG_ACCEL_CONFIG, &zero, 1U);
}

void mpu6050_parse_raw_bytes(const uint8_t buf[6], mpu6050_raw_t *out)
{
  if (buf == NULL || out == NULL)
  {
    return;
  }
  out->ax = (int16_t)(((uint16_t)buf[0] << 8) | (uint16_t)buf[1]);
  out->ay = (int16_t)(((uint16_t)buf[2] << 8) | (uint16_t)buf[3]);
  out->az = (int16_t)(((uint16_t)buf[4] << 8) | (uint16_t)buf[5]);
}

bus_status_t mpu6050_read_accel_raw(const mpu6050_t *dev, mpu6050_raw_t *out)
{
  if (dev == NULL || dev->bus == NULL || dev->bus->mem_read == NULL || out == NULL)
  {
    return BUS_ERR_PARAM;
  }

  uint8_t buf[6] = {0};
  bus_status_t st = dev->bus->mem_read(dev->bus->ctx, dev->addr7, MPU6050_REG_ACCEL_XOUT_H, buf, 6U);
  if (st != BUS_OK)
  {
    return st;
  }

  mpu6050_parse_raw_bytes(buf, out);
  return BUS_OK;
}

void mpu6050_raw_to_mg(const mpu6050_raw_t *raw, mpu6050_mg_t *out)
{
  if (raw == NULL || out == NULL)
  {
    return;
  }
  out->ax_mg = raw_axis_to_mg(raw->ax);
  out->ay_mg = raw_axis_to_mg(raw->ay);
  out->az_mg = raw_axis_to_mg(raw->az);

  uint64_t sq = (uint64_t)((int64_t)out->ax_mg * (int64_t)out->ax_mg)
              + (uint64_t)((int64_t)out->ay_mg * (int64_t)out->ay_mg)
              + (uint64_t)((int64_t)out->az_mg * (int64_t)out->az_mg);
  out->mag_mg = isqrt_u64(sq);
}