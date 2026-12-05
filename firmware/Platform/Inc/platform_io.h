#ifndef PLATFORM_IO_H_
#define PLATFORM_IO_H_

#include <stdint.h>
#include "stm32c0xx_hal.h"
#include "bus_if.h"
#include "board_pins.h"

void platform_io_init(void);
void platform_adc_bind(adc_if_t *adc_if, ADC_HandleTypeDef *hadc);
void platform_uart_bind(uart_io_t *uart_io, UART_HandleTypeDef *huart);
void platform_leds_set(uint8_t arm_on, uint8_t alert_on);
uint8_t platform_btn_read(void);
uint32_t platform_tick_ms(void);

uint32_t platform_uart_rx_bytes(void);
uint32_t platform_uart_ore_count(void);
void platform_uart_irq_enable(void);
void platform_uart_on_rx_byte(uint8_t ch);
void platform_uart_panic_str(const char *str);

void platform_btn_irq_init(void);
void platform_btn_on_press(uint32_t t_press_us);
void platform_btn_irq_clear(void);
uint32_t platform_btn_irq_edges(void);

static inline void platform_probe_tick_on(void) {
    BOARD_PROBE_TICK_PORT->BSRR = (uint32_t)BOARD_PROBE_TICK_PIN;
}
static inline void platform_probe_tick_off(void) {
    BOARD_PROBE_TICK_PORT->BSRR = (uint32_t)BOARD_PROBE_TICK_PIN << 16U;
}

#endif /* PLATFORM_IO_H_ */
