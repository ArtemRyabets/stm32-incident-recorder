#ifndef INC_SSD1306_H_
#define INC_SSD1306_H_

#include "stm32c0xx_hal.h"
#include <stdint.h>

#define SSD1306_I2C_ADDR (0x3CU << 1)
#define SSD1306_MAX_COLS 21U

HAL_StatusTypeDef ssd1306_init(I2C_HandleTypeDef *hi2c);
HAL_StatusTypeDef ssd1306_clear(I2C_HandleTypeDef *hi2c);
HAL_StatusTypeDef ssd1306_draw_line(I2C_HandleTypeDef *hi2c, uint8_t page, const char *text);

#endif /* INC_SSD1306_H_ */