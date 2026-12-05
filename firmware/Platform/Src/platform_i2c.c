#include "platform_i2c.h"
#include <stddef.h>

static void delay_i2c_byte(void) {
    for (volatile uint32_t i = 0; i < 300U; i++) { __NOP(); }
}

static void i2c_prepare(I2C_HandleTypeDef *hi2c) {
    if ((hi2c->Instance->ISR & (I2C_ISR_BUSY | I2C_ISR_TXIS)) != 0U) {
        CLEAR_BIT(hi2c->Instance->CR1, I2C_CR1_PE);
        for (volatile int i = 0; i < 20; i++) { __NOP(); }
        SET_BIT(hi2c->Instance->CR1, I2C_CR1_PE);
    }
}

static bus_status_t i2c_tx_prefix_and_buf(I2C_HandleTypeDef *hi2c, uint8_t addr7,
                                          uint8_t has_prefix, uint8_t prefix,
                                          const uint8_t *buf, uint16_t len) {
    uint16_t total = len + (has_prefix ? 1U : 0U);
    if (hi2c == NULL || total == 0U || total > 255U || (len > 0U && buf == NULL)) {
        return BUS_ERR_PARAM;
    }
    uint16_t dev_addr8 = (uint16_t)((uint16_t)addr7 << 1);
    i2c_prepare(hi2c);
    hi2c->Instance->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF;
    hi2c->Instance->CR2 = ((uint32_t)dev_addr8 & I2C_CR2_SADD)
                        | ((uint32_t)total << I2C_CR2_NBYTES_Pos)
                        | I2C_CR2_AUTOEND
                        | I2C_CR2_START;
    uint32_t t0 = HAL_GetTick();
    for (uint16_t i = 0; i < total; i++) {
        while ((hi2c->Instance->ISR & (I2C_ISR_TXIS | I2C_ISR_NACKF)) == 0U) {
            if ((HAL_GetTick() - t0) > 100U) { return BUS_ERR_TIMEOUT; }
        }
        if ((hi2c->Instance->ISR & I2C_ISR_NACKF) != 0U) {
            hi2c->Instance->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
            return BUS_ERR_NACK;
        }
        uint8_t byte_val = (has_prefix && i == 0U) ? prefix : buf[has_prefix ? (i - 1U) : i];
        hi2c->Instance->TXDR = byte_val;
        delay_i2c_byte();
    }
    while ((hi2c->Instance->ISR & I2C_ISR_STOPF) == 0U) {
        if ((HAL_GetTick() - t0) > 100U) { return BUS_ERR_TIMEOUT; }
    }
    hi2c->Instance->ICR = I2C_ICR_STOPCF;
    return BUS_OK;
}

static bus_status_t i2c_rx_buf(I2C_HandleTypeDef *hi2c, uint8_t addr7,
                               uint8_t *buf, uint16_t len) {
    if (hi2c == NULL || buf == NULL || len == 0U || len > 255U) {
        return BUS_ERR_PARAM;
    }
    uint16_t dev_addr8 = (uint16_t)((uint16_t)addr7 << 1);
    i2c_prepare(hi2c);
    hi2c->Instance->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF;
    hi2c->Instance->CR2 = ((uint32_t)dev_addr8 & I2C_CR2_SADD)
                        | I2C_CR2_RD_WRN
                        | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
                        | I2C_CR2_AUTOEND
                        | I2C_CR2_START;
    uint32_t t0 = HAL_GetTick();
    for (uint16_t i = 0; i < len; i++) {
        while ((hi2c->Instance->ISR & (I2C_ISR_RXNE | I2C_ISR_NACKF)) == 0U) {
            if ((HAL_GetTick() - t0) > 100U) { return BUS_ERR_TIMEOUT; }
        }
        if ((hi2c->Instance->ISR & I2C_ISR_NACKF) != 0U) {
            hi2c->Instance->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
            return BUS_ERR_NACK;
        }
        buf[i] = (uint8_t)hi2c->Instance->RXDR;
    }
    while ((hi2c->Instance->ISR & I2C_ISR_STOPF) == 0U) {
        if ((HAL_GetTick() - t0) > 100U) { return BUS_ERR_TIMEOUT; }
    }
    hi2c->Instance->ICR = I2C_ICR_STOPCF;
    return BUS_OK;
}

static bus_status_t plat_i2c_write(void *ctx, uint8_t a, const uint8_t *d, uint16_t n) {
    return i2c_tx_prefix_and_buf((I2C_HandleTypeDef *)ctx, a, 0U, 0U, d, n);
}
static bus_status_t plat_i2c_read(void *ctx, uint8_t a, uint8_t *d, uint16_t n) {
    return i2c_rx_buf((I2C_HandleTypeDef *)ctx, a, d, n);
}
static bus_status_t plat_i2c_mem_write(void *ctx, uint8_t a, uint8_t r, const uint8_t *d, uint16_t n) {
    return i2c_tx_prefix_and_buf((I2C_HandleTypeDef *)ctx, a, 1U, r, d, n);
}
static bus_status_t plat_i2c_mem_read(void *ctx, uint8_t a, uint8_t r, uint8_t *d, uint16_t n) {
    I2C_HandleTypeDef *hi2c = (I2C_HandleTypeDef *)ctx;
    bus_status_t st = i2c_tx_prefix_and_buf(hi2c, a, 1U, r, NULL, 0U);
    if (st != BUS_OK) { return st; }
    return i2c_rx_buf(hi2c, a, d, n);
}
static bus_status_t plat_i2c_probe(void *ctx, uint8_t a) {
    uint8_t dummy = 0x00U;
    return i2c_tx_prefix_and_buf((I2C_HandleTypeDef *)ctx, a, 0U, 0U, &dummy, 1U);
}

void platform_i2c_bind(i2c_bus_t *bus, I2C_HandleTypeDef *hi2c) {
    if (bus == NULL) { return; }
    bus->ctx       = hi2c;
    bus->write     = plat_i2c_write;
    bus->read      = plat_i2c_read;
    bus->mem_write = plat_i2c_mem_write;
    bus->mem_read  = plat_i2c_mem_read;
    bus->probe     = plat_i2c_probe;
}
