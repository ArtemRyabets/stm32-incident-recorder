#include "selftest.h"
#include <stdio.h>
#include <string.h>

static void emit(const uart_io_t *io, const char *s)
{
  if (io != NULL && io->write_str != NULL && s != NULL)
  {
    io->write_str(io->ctx, s);
  }
}

uint8_t selftest_run(const mpu6050_t *mpu,
                     const ssd1306_t *oled,
                     const ldr_t *ldr,
                     const uart_io_t *io,
                     SelftestReport *out)
{
  SelftestReport rep;
  char line[160];
  memset(&rep, 0, sizeof(rep));

  emit(io, "[SELFTEST] BEGIN\r\n");

  /* 1. MPU6050: ID + физическая правдоподобность |a| ~ 1g (1000 mg +-15%) */
  bus_status_t st_id = mpu6050_read_who_am_i(mpu, &rep.mpu_id);
  bus_status_t st_acc = mpu6050_read_accel_raw(mpu, &rep.mpu_raw);
  if (st_acc == BUS_OK)
  {
    mpu6050_raw_to_mg(&rep.mpu_raw, &rep.mpu_mg);
  }
  rep.mpu_ok = (st_id == BUS_OK
             && rep.mpu_id == MPU6050_WHO_AM_I_EXPECTED
             && st_acc == BUS_OK
             && rep.mpu_mg.mag_mg >= SELFTEST_ACC_MIN_MG
             && rep.mpu_mg.mag_mg <= SELFTEST_ACC_MAX_MG) ? 1U : 0U;

  snprintf(line, sizeof(line),
           "[SELFTEST] MPU6050 id=0x%02X raw=(%d,%d,%d) mag_mg=%lu status=%s\r\n",
           (unsigned int)rep.mpu_id,
           (int)rep.mpu_raw.ax, (int)rep.mpu_raw.ay, (int)rep.mpu_raw.az,
           (unsigned long)rep.mpu_mg.mag_mg,
           rep.mpu_ok ? "PASS" : "FAIL");
  emit(io, line);

  /* 2. SSD1306: проверка ACK на шине I2C */
  bus_status_t st_oled = ssd1306_probe(oled);
  rep.oled_ok = (st_oled == BUS_OK) ? 1U : 0U;
  snprintf(line, sizeof(line),
           "[SELFTEST] SSD1306 addr=0x%02X status=%s\r\n",
           (unsigned int)((oled != NULL) ? oled->addr7 : 0U),
           rep.oled_ok ? "PASS" : "FAIL");
  emit(io, line);

  /* 3. LDR (ADC1): пересчет в мВ и проценты */
  bus_status_t st_ldr = ldr_read_raw(ldr, &rep.ldr_raw);
  if (st_ldr == BUS_OK)
  {
    rep.ldr_mv = ldr_raw_to_mv(ldr, rep.ldr_raw);
    rep.ldr_pct = ldr_raw_to_percent(rep.ldr_raw);
  }
  rep.ldr_ok = (st_ldr == BUS_OK && rep.ldr_raw <= LDR_ADC_MAX_RAW) ? 1U : 0U;
  snprintf(line, sizeof(line),
           "[SELFTEST] LDR raw=%u mv=%u pct=%u status=%s\r\n",
           (unsigned int)rep.ldr_raw, (unsigned int)rep.ldr_mv,
           (unsigned int)rep.ldr_pct, rep.ldr_ok ? "PASS" : "FAIL");
  emit(io, line);

  rep.all_passed = (rep.mpu_ok && rep.oled_ok && rep.ldr_ok) ? 1U : 0U;
  snprintf(line, sizeof(line), "[SELFTEST] RESULT=%s\r\n",
           rep.all_passed ? "PASS" : "FAIL");
  emit(io, line);

  if (out != NULL)
  {
    *out = rep;
  }
  return rep.all_passed;
}

bus_status_t selftest_diag_nack(const i2c_bus_t *bus,
                                const uart_io_t *io,
                                uint8_t bad_addr7)
{
  char line[96];
  if (bus == NULL || bus->probe == NULL)
  {
    return BUS_ERR_PARAM;
  }
  bus_status_t st = bus->probe(bus->ctx, bad_addr7);
  snprintf(line, sizeof(line),
           "[DIAG] I2C probe addr=0x%02X result=%s (%d)\r\n",
           (unsigned int)bad_addr7,
           (st == BUS_ERR_NACK) ? "NACK" : ((st == BUS_OK) ? "ACK" : "ERR"),
           (int)st);
  emit(io, line);
  return st;
}