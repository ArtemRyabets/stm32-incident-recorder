#ifndef DEVICES_BUS_IF_H_
#define DEVICES_BUS_IF_H_

#include <stdint.h>

typedef enum {
  BUS_OK          =  0,
  BUS_ERR_NACK    = -1,
  BUS_ERR_TIMEOUT = -2,
  BUS_ERR_PARAM   = -3,
  BUS_ERR_IO      = -4
} bus_status_t;

typedef struct {
  void *ctx;
  bus_status_t (*write)(void *ctx, uint8_t addr7, const uint8_t *data, uint16_t len);
  bus_status_t (*read)(void *ctx, uint8_t addr7, uint8_t *data, uint16_t len);
  bus_status_t (*mem_write)(void *ctx, uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);
  bus_status_t (*mem_read)(void *ctx, uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len);
  bus_status_t (*probe)(void *ctx, uint8_t addr7);
} i2c_bus_t;

typedef struct {
  void *ctx;
  bus_status_t (*read_raw)(void *ctx, uint16_t *out_raw);
} adc_if_t;

typedef struct {
  void *ctx;
  void (*write_str)(void *ctx, const char *str);
  int (*read_byte)(void *ctx, uint8_t *out_byte);
} uart_io_t;

#endif /* DEVICES_BUS_IF_H_ */