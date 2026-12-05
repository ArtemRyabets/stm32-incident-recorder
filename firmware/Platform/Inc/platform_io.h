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

/* ЛР3, сценарії 6.2 (потік команд): лічильники прийому USART2 з моменту старту.
 * ore — скільки разів спрацювало переповнення приймача (втрачено щонайменше
 * по одному байту на кожне); точна кількість втрат = надіслано − rx_bytes. */
uint32_t platform_uart_rx_bytes(void);
uint32_t platform_uart_ore_count(void);

/* ЛР4: USART2 — RX через переривання і чергу FreeRTOS, TX під м'ютексом (див. platform_io.c) */
void platform_uart_rtos_init(uint32_t rx_len);
void platform_uart_wait_rx(void);        /* блокує задачу до появи байта */
uint32_t platform_uart_rx_q_drop(void);  /* байтів, які не вмістились у чергу RX */
uint32_t platform_uart_rx_q_max(void);   /* найбільше заповнення черги RX */
void platform_uart_panic_str(const char *str); /* аварійний вивід з хуків ядра */

void platform_btn_irq_init(void);
/* ЛР4: викликається з EXTI, коли натискання прийнято (перевизначає main.c) */
void platform_btn_on_press(uint32_t t_press_us);

uint8_t platform_btn_irq_peek(uint32_t *t_press_us, uint8_t *released);
void platform_btn_irq_clear(void);
uint32_t platform_btn_irq_edges(void);

/* ЛР3, методичка §5.3: службовий пін для логічного аналізатора.
 * Один запис у BSRR — мінімальна вартість і відсутність гонок з іншими пінами порту. */
static inline void platform_probe_tick_on(void)
{
    BOARD_PROBE_TICK_PORT->BSRR = (uint32_t)BOARD_PROBE_TICK_PIN;
}

static inline void platform_probe_tick_off(void)
{
    BOARD_PROBE_TICK_PORT->BSRR = (uint32_t)BOARD_PROBE_TICK_PIN << 16U;
}

#endif /* PLATFORM_IO_H_ */