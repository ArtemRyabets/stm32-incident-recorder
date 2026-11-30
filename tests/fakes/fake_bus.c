#include "fake_bus.h"
#include <string.h>

static bus_status_t check_fault(fake_i2c_t *f, uint8_t addr7)
{
    if (f->nack_addr7 != 0U && addr7 == f->nack_addr7)
    {
        return BUS_ERR_NACK;
    }
    if (f->fail_on_call != 0U && f->tx_count == f->fail_on_call)
    {
        return (f->force_status != BUS_OK) ? f->force_status : BUS_ERR_TIMEOUT;
    }
    if (f->fail_on_call == 0U && f->force_status != BUS_OK)
    {
        return f->force_status;
    }
    return BUS_OK;
}

static void record_tx(fake_i2c_t *f, fake_i2c_op_t op, uint8_t addr7,
                      uint8_t reg, uint16_t len, uint8_t first_byte)
{
    if (f->tx_count < FAKE_I2C_MAX_LOG)
    {
        f->log[f->tx_count].op = op;
        f->log[f->tx_count].addr7 = addr7;
        f->log[f->tx_count].reg = reg;
        f->log[f->tx_count].len = len;
        f->log[f->tx_count].first_byte = first_byte;
    }
    f->tx_count++;
}

static bus_status_t mock_i2c_write(void *ctx, uint8_t addr7, const uint8_t *data, uint16_t len)
{
    fake_i2c_t *f = (fake_i2c_t *)ctx;
    record_tx(f, I2C_OP_WRITE, addr7, 0U, len, (data != NULL && len > 0U) ? data[0] : 0U);
    return check_fault(f, addr7);
}

static bus_status_t mock_i2c_read(void *ctx, uint8_t addr7, uint8_t *data, uint16_t len)
{
    fake_i2c_t *f = (fake_i2c_t *)ctx;
    record_tx(f, I2C_OP_READ, addr7, 0U, len, 0U);
    bus_status_t st = check_fault(f, addr7);
    if (st == BUS_OK && data != NULL)
    {
        for (uint16_t i = 0; i < len; i++)
        {
            data[i] = f->regs[i & 0xFFU];
        }
    }
    return st;
}

static bus_status_t mock_i2c_mem_write(void *ctx, uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len)
{
    fake_i2c_t *f = (fake_i2c_t *)ctx;
    record_tx(f, I2C_OP_MEM_WRITE, addr7, reg, len, (data != NULL && len > 0U) ? data[0] : 0U);
    bus_status_t st = check_fault(f, addr7);
    if (st == BUS_OK && data != NULL)
    {
        for (uint16_t i = 0; i < len; i++)
        {
            f->regs[(uint8_t)(reg + i)] = data[i];
        }
    }
    return st;
}

static bus_status_t mock_i2c_mem_read(void *ctx, uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len)
{
    fake_i2c_t *f = (fake_i2c_t *)ctx;
    record_tx(f, I2C_OP_MEM_READ, addr7, reg, len, 0U);
    bus_status_t st = check_fault(f, addr7);
    if (st == BUS_OK && data != NULL)
    {
        for (uint16_t i = 0; i < len; i++)
        {
            data[i] = f->regs[(uint8_t)(reg + i)];
        }
    }
    return st;
}

static bus_status_t mock_i2c_probe(void *ctx, uint8_t addr7)
{
    fake_i2c_t *f = (fake_i2c_t *)ctx;
    record_tx(f, I2C_OP_PROBE, addr7, 0U, 0U, 0U);
    return check_fault(f, addr7);
}

void fake_i2c_reset(fake_i2c_t *f, i2c_bus_t *bus)
{
    memset(f, 0, sizeof(*f));
    f->force_status = BUS_OK;
    bus->ctx = f;
    bus->write = mock_i2c_write;
    bus->read = mock_i2c_read;
    bus->mem_write = mock_i2c_mem_write;
    bus->mem_read = mock_i2c_mem_read;
    bus->probe = mock_i2c_probe;
}

static bus_status_t stub_adc_read(void *ctx, uint16_t *out_raw)
{
    fake_adc_t *f = (fake_adc_t *)ctx;
    f->read_count++;
    if (f->status != BUS_OK)
    {
        return f->status;
    }
    *out_raw = f->raw_value;
    return BUS_OK;
}

void fake_adc_reset(fake_adc_t *f, adc_if_t *adc, uint16_t raw_val)
{
    memset(f, 0, sizeof(*f));
    f->raw_value = raw_val;
    f->status = BUS_OK;
    adc->ctx = f;
    adc->read_raw = stub_adc_read;
}

static void stub_uart_write(void *ctx, const char *str)
{
    fake_uart_t *f = (fake_uart_t *)ctx;
    if (str == NULL)
    {
        return;
    }
    size_t len = strlen(str);
    if (f->tx_len + len >= FAKE_UART_BUF_SZ)
    {
        len = (FAKE_UART_BUF_SZ - 1U) - f->tx_len;
    }
    memcpy(&f->tx_buf[f->tx_len], str, len);
    f->tx_len += (uint32_t)len;
    f->tx_buf[f->tx_len] = '\0';
}

static int stub_uart_read(void *ctx, uint8_t *out_byte)
{
    fake_uart_t *f = (fake_uart_t *)ctx;
    if (f->rx_data == NULL || f->rx_data[f->rx_pos] == '\0')
    {
        return 0;
    }
    *out_byte = (uint8_t)f->rx_data[f->rx_pos++];
    return 1;
}

void fake_uart_reset(fake_uart_t *f, uart_io_t *io, const char *rx_input)
{
    memset(f, 0, sizeof(*f));
    f->rx_data = rx_input;
    io->ctx = f;
    io->write_str = stub_uart_write;
    io->read_byte = stub_uart_read;
}