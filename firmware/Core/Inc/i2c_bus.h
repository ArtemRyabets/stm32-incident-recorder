#ifndef INC_I2C_BUS_H_
#define INC_I2C_BUS_H_

#include "stm32c0xx_hal.h"
#include <stdint.h>

void i2c_bus_prepare(I2C_HandleTypeDef *hi2c);
HAL_StatusTypeDef i2c_bus_write(I2C_HandleTypeDef *hi2c, uint16_t dev_addr,
                                const uint8_t *buf, uint16_t len);
HAL_StatusTypeDef i2c_bus_write_reg(I2C_HandleTypeDef *hi2c, uint16_t dev_addr,
                                    uint8_t reg, uint8_t val);
HAL_StatusTypeDef i2c_bus_read_regs(I2C_HandleTypeDef *hi2c, uint16_t dev_addr,
                                    uint8_t reg, uint8_t *dst, uint16_t len);

#endif /* INC_I2C_BUS_H_ */