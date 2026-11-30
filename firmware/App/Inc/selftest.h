#ifndef APP_SELFTEST_H_
#define APP_SELFTEST_H_

#include <stdint.h>
#include "bus_if.h"
#include "mpu6050.h"
#include "ssd1306.h"
#include "ldr.h"

#define SELFTEST_ACC_MIN_MG 850U
#define SELFTEST_ACC_MAX_MG 1150U

typedef struct {
  uint8_t mpu_ok;
  uint8_t mpu_id;
  mpu6050_raw_t mpu_raw;
  mpu6050_mg_t mpu_mg;

  uint8_t oled_ok;

  uint8_t ldr_ok;
  uint16_t ldr_raw;
  uint16_t ldr_mv;
  uint8_t ldr_pct;

  uint8_t all_passed;
} SelftestReport;

uint8_t selftest_run(const mpu6050_t *mpu,
                     const ssd1306_t *oled,
                     const ldr_t *ldr,
                     const uart_io_t *io,
                     SelftestReport *out);

bus_status_t selftest_diag_nack(const i2c_bus_t *bus,
                                const uart_io_t *io,
                                uint8_t bad_addr7);

#endif /* APP_SELFTEST_H_ */