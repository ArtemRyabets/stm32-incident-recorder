#ifndef PLATFORM_I2C_H_
#define PLATFORM_I2C_H_

#include "stm32c0xx_hal.h"
#include "bus_if.h"

void platform_i2c_bind(i2c_bus_t *bus, I2C_HandleTypeDef *hi2c);

#endif /* PLATFORM_I2C_H_ */