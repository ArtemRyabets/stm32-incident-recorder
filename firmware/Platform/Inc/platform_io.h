#ifndef PLATFORM_IO_H_
#define PLATFORM_IO_H_

#include <stdint.h>
#include "stm32c0xx_hal.h"
#include "bus_if.h"

void platform_io_init(void);
void platform_adc_bind(adc_if_t *adc_if, ADC_HandleTypeDef *hadc);
void platform_uart_bind(uart_io_t *uart_io, UART_HandleTypeDef *huart);
void platform_leds_set(uint8_t arm_on, uint8_t alert_on);
uint8_t platform_btn_read(void);
uint32_t platform_tick_ms(void);

void platform_btn_irq_init(void);

uint8_t platform_btn_irq_peek(uint32_t *t_press_us, uint8_t *released);
void platform_btn_irq_clear(void);
uint32_t platform_btn_irq_edges(void);

#endif /* PLATFORM_IO_H_ */