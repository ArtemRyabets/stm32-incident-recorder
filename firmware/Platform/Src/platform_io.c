#include "platform_io.h"
#include "board_pins.h"
#include "platform_perf.h"
#include <stddef.h>

void platform_io_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef cfg = {0};
    cfg.Pin   = BOARD_DBG_ADC_PIN;
    cfg.Mode  = GPIO_MODE_OUTPUT_PP;
    cfg.Pull  = GPIO_NOPULL;
    cfg.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(BOARD_DBG_ADC_PORT, &cfg);
    HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_RESET);

    __HAL_RCC_GPIOB_CLK_ENABLE();
    cfg.Pin = BOARD_PROBE_TICK_PIN;
    HAL_GPIO_Init(BOARD_PROBE_TICK_PORT, &cfg);
    HAL_GPIO_WritePin(BOARD_PROBE_TICK_PORT, BOARD_PROBE_TICK_PIN, GPIO_PIN_RESET);
}

static bus_status_t plat_adc_read_raw(void *ctx, uint16_t *out_raw) {
    ADC_HandleTypeDef *hadc = (ADC_HandleTypeDef *)ctx;
    if (hadc == NULL || out_raw == NULL) { return BUS_ERR_PARAM; }
    ADC_TypeDef *a = hadc->Instance;
    uint8_t ok = 0U;
    uint32_t t0 = HAL_GetTick();
    HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_SET);
    if ((a->CR & ADC_CR_ADEN) == 0U) {
        a->ISR |= ADC_ISR_ADRDY;
        a->CR |= ADC_CR_ADEN;
        while ((a->ISR & ADC_ISR_ADRDY) == 0U) {
            if ((HAL_GetTick() - t0) > 50U) { break; }
        }
    }
    if ((a->ISR & ADC_ISR_ADRDY) != 0U) {
        a->CR |= ADC_CR_ADSTART;
        while ((a->ISR & ADC_ISR_EOC) == 0U) {
            if ((HAL_GetTick() - t0) > 50U) { break; }
        }
        if ((a->ISR & ADC_ISR_EOC) != 0U) {
            *out_raw = (uint16_t)(a->DR & 0x0FFFU);
            ok = 1U;
        }
    }
    for (volatile uint32_t i = 0; i < 150U; i++) { __NOP(); }
    HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_RESET);
    return (ok != 0U) ? BUS_OK : BUS_ERR_TIMEOUT;
}

void platform_adc_bind(adc_if_t *adc_if, ADC_HandleTypeDef *hadc) {
    if (adc_if == NULL) { return; }
    adc_if->ctx = hadc;
    adc_if->read_raw = plat_adc_read_raw;
}

/* USART2: owned solely by AO_Console for TX (no mutex!), RX via ISR hook */
static UART_HandleTypeDef *s_huart = NULL;
static volatile uint32_t s_uart_rx_bytes = 0U;
static volatile uint32_t s_uart_ore      = 0U;

static void plat_uart_write_str(void *ctx, const char *str) {
    UART_HandleTypeDef *huart = (UART_HandleTypeDef *)ctx;
    if (huart == NULL || str == NULL) { return; }
    USART_TypeDef *u = huart->Instance;
    while (*str != '\0') {
        while ((u->ISR & USART_ISR_TXE_TXFNF) == 0U) {}
        u->TDR = (uint8_t)*str++;
    }
}

static int plat_uart_read_byte(void *ctx, uint8_t *out_byte) {
    (void)ctx; (void)out_byte;
    return 0;
}

void platform_uart_bind(uart_io_t *uart_io, UART_HandleTypeDef *huart) {
    if (uart_io == NULL) { return; }
    s_huart = huart;
    uart_io->ctx = huart;
    uart_io->write_str = plat_uart_write_str;
    uart_io->read_byte = plat_uart_read_byte;
}

void platform_uart_irq_enable(void) {
    if (s_huart != NULL) {
        s_huart->Instance->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF;
        s_huart->Instance->CR1 |= USART_CR1_RXNEIE_RXFNEIE;
    }
    HAL_NVIC_SetPriority(USART2_IRQn, 2U, 0U);
    NVIC_EnableIRQ(USART2_IRQn);
}

void platform_uart_panic_str(const char *str) {
    if (s_huart == NULL || str == NULL) { return; }
    USART_TypeDef *u = s_huart->Instance;
    while (*str != '\0') {
        while ((u->ISR & USART_ISR_TXE_TXFNF) == 0U) {}
        u->TDR = (uint8_t)*str++;
    }
    while ((u->ISR & USART_ISR_TC) == 0U) {}
}

__attribute__((weak)) void platform_uart_on_rx_byte(uint8_t ch) { (void)ch; }

void USART2_IRQHandler(void) {
    USART_TypeDef *u = USART2;
    uint32_t isr = u->ISR;
    if ((isr & USART_ISR_ORE) != 0U) { s_uart_ore++; }
    if ((isr & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) != 0U) {
        u->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF;
    }
    if ((isr & USART_ISR_RXNE_RXFNE) != 0U) {
        uint8_t b = (uint8_t)(u->RDR & 0xFFU);
        s_uart_rx_bytes++;
        platform_uart_on_rx_byte(b);
    }
}

uint32_t platform_uart_rx_bytes(void) { return s_uart_rx_bytes; }
uint32_t platform_uart_ore_count(void) { return s_uart_ore; }

void platform_leds_set(uint8_t arm_on, uint8_t alert_on) {
    HAL_GPIO_WritePin(BOARD_LED_ARM_PORT, BOARD_LED_ARM_PIN, arm_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(BOARD_LED_ALERT_PORT, BOARD_LED_ALERT_PIN, alert_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

uint8_t platform_btn_read(void) {
    return (HAL_GPIO_ReadPin(BOARD_BTN_ACTION_PORT, BOARD_BTN_ACTION_PIN) == GPIO_PIN_RESET) ? 1U : 0U;
}

uint32_t platform_tick_ms(void) { return HAL_GetTick(); }

/* Button EXTI */
#define BTN_QUIET_US 20000U
static volatile uint32_t s_btn_last_edge_us = 0U;
static volatile uint8_t  s_btn_pending      = 0U;
static volatile uint32_t s_btn_edges        = 0U;

void platform_btn_irq_init(void) {
    GPIO_InitTypeDef cfg = {0};
    cfg.Pin   = BOARD_BTN_ACTION_PIN;
    cfg.Mode  = GPIO_MODE_IT_RISING_FALLING;
    cfg.Pull  = GPIO_PULLUP;
    cfg.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(BOARD_BTN_ACTION_PORT, &cfg);
    s_btn_last_edge_us = platform_perf_now_us();
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, TICK_INT_PRIORITY, 0U);
    NVIC_EnableIRQ(EXTI4_15_IRQn);
}

__attribute__((weak)) void platform_btn_on_press(uint32_t t_press_us) { (void)t_press_us; }

void EXTI4_15_IRQHandler(void) {
    uint32_t now = platform_perf_now_us_isr();
    int32_t diff = (int32_t)(now - s_btn_last_edge_us);
    uint32_t quiet = (diff > 0) ? (uint32_t)diff : 0U;

    if ((EXTI->FPR1 & BOARD_BTN_ACTION_PIN) != 0U) {
        EXTI->FPR1 = BOARD_BTN_ACTION_PIN;
        s_btn_edges++;
        if (s_btn_pending == 0U && quiet >= BTN_QUIET_US) {
            s_btn_pending = 1U;
            platform_btn_on_press(now);
        }
        s_btn_last_edge_us = now;
    }
    if ((EXTI->RPR1 & BOARD_BTN_ACTION_PIN) != 0U) {
        EXTI->RPR1 = BOARD_BTN_ACTION_PIN;
        s_btn_edges++;
        s_btn_last_edge_us = now;
    }
}

void platform_btn_irq_clear(void) {
    __disable_irq();
    s_btn_pending = 0U;
    __enable_irq();
}

uint32_t platform_btn_irq_edges(void) { return s_btn_edges; }
