#ifndef TESTS_FAKE_BUS_H_
#define TESTS_FAKE_BUS_H_

#include <stdint.h>
#include "bus_if.h"

#define FAKE_I2C_MAX_LOG 64U
#define FAKE_UART_BUF_SZ 2048U

typedef enum
{
    I2C_OP_WRITE = 1,
    I2C_OP_READ,
    I2C_OP_MEM_WRITE,
    I2C_OP_MEM_READ,
    I2C_OP_PROBE
} fake_i2c_op_t;

typedef struct
{
    fake_i2c_op_t op;
    uint8_t addr7;
    uint8_t reg;
    uint16_t len;
    uint8_t first_byte;
} fake_i2c_tx_t;

typedef struct
{
    uint8_t regs[256];
    bus_status_t force_status;
    uint32_t fail_on_call; /* 1-based call index to fail, 0 = disabled */
    uint8_t nack_addr7;    /* return BUS_ERR_NACK for this address, 0 = disabled */
    fake_i2c_tx_t log[FAKE_I2C_MAX_LOG];
    uint32_t tx_count;
} fake_i2c_t;

typedef struct
{
    uint16_t raw_value;
    bus_status_t status;
    uint32_t read_count;
} fake_adc_t;

typedef struct
{
    char tx_buf[FAKE_UART_BUF_SZ];
    uint32_t tx_len;
    const char *rx_data;
    uint32_t rx_pos;
} fake_uart_t;

void fake_i2c_reset(fake_i2c_t *f, i2c_bus_t *bus);
void fake_adc_reset(fake_adc_t *f, adc_if_t *adc, uint16_t raw_val);
void fake_uart_reset(fake_uart_t *f, uart_io_t *io, const char *rx_input);

#endif /* TESTS_FAKE_BUS_H_ */