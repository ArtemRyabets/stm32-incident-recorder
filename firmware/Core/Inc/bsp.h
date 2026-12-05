#ifndef CORE_BSP_H_
#define CORE_BSP_H_

#include "main.h"
#include "app_ao.h"

void bsp_hw_bind(I2C_HandleTypeDef *hi2c, ADC_HandleTypeDef *hadc, UART_HandleTypeDef *huart);
void bsp_register_ao(QActive * const ao, uint8_t q_len);
void app_os_tick_isr(void);
void xPortSysTickHandler(void);

#endif /* CORE_BSP_H_ */
