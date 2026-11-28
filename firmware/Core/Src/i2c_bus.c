#include "i2c_bus.h"

static void delay_i2c_byte(void)
{
  for (volatile uint32_t i = 0; i < 300U; i++)
  {
    __NOP();
  }
}

void i2c_bus_prepare(I2C_HandleTypeDef *hi2c)
{
  if (hi2c->Instance->ISR & (I2C_ISR_BUSY | I2C_ISR_TXIS))
  {
    CLEAR_BIT(hi2c->Instance->CR1, I2C_CR1_PE);
    for (volatile int i = 0; i < 20; i++)
    {
      __NOP();
    }
    SET_BIT(hi2c->Instance->CR1, I2C_CR1_PE);
  }
}

HAL_StatusTypeDef i2c_bus_write(I2C_HandleTypeDef *hi2c, uint16_t dev_addr,
                                const uint8_t *buf, uint16_t len)
{
  if (len == 0U || len > 255U)
  {
    return HAL_ERROR;
  }

  i2c_bus_prepare(hi2c);
  hi2c->Instance->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF;
  hi2c->Instance->CR2 = ((uint32_t)dev_addr & I2C_CR2_SADD)
                      | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
                      | I2C_CR2_AUTOEND
                      | I2C_CR2_START;

  uint32_t t0 = HAL_GetTick();
  for (uint16_t i = 0; i < len; i++)
  {
    while ((hi2c->Instance->ISR & (I2C_ISR_TXIS | I2C_ISR_NACKF)) == 0U)
    {
      if ((HAL_GetTick() - t0) > 100U)
      {
        return HAL_TIMEOUT;
      }
    }
    if (hi2c->Instance->ISR & I2C_ISR_NACKF)
    {
      hi2c->Instance->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
      return HAL_ERROR;
    }
    hi2c->Instance->TXDR = buf[i];
    delay_i2c_byte();
  }

  while ((hi2c->Instance->ISR & I2C_ISR_STOPF) == 0U)
  {
    if ((HAL_GetTick() - t0) > 100U)
    {
      return HAL_TIMEOUT;
    }
  }
  hi2c->Instance->ICR = I2C_ICR_STOPCF;
  return HAL_OK;
}

HAL_StatusTypeDef i2c_bus_write_reg(I2C_HandleTypeDef *hi2c, uint16_t dev_addr,
                                    uint8_t reg, uint8_t val)
{
  uint8_t buf[2] = { reg, val };
  return i2c_bus_write(hi2c, dev_addr, buf, 2U);
}

HAL_StatusTypeDef i2c_bus_read_regs(I2C_HandleTypeDef *hi2c, uint16_t dev_addr,
                                    uint8_t reg, uint8_t *dst, uint16_t len)
{
  HAL_StatusTypeDef st = i2c_bus_write(hi2c, dev_addr, &reg, 1U);
  if (st != HAL_OK)
  {
    return st;
  }
  i2c_bus_prepare(hi2c);
  return HAL_I2C_Master_Receive(hi2c, dev_addr, dst, len, 100U);
}