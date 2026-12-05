#include "platform_io.h"
#include "board_pins.h"
#include "platform_perf.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include <stddef.h>
#include <string.h>

void platform_io_init(void)
{
  __HAL_RCC_GPIOA_CLK_ENABLE();

  GPIO_InitTypeDef cfg = {0};
  cfg.Pin = BOARD_DBG_ADC_PIN;
  cfg.Mode = GPIO_MODE_OUTPUT_PP;
  cfg.Pull = GPIO_NOPULL;
  cfg.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(BOARD_DBG_ADC_PORT, &cfg);
  HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_RESET);

  /* ЛР3: службовий пін тіку (методичка, §5.3) */
  __HAL_RCC_GPIOB_CLK_ENABLE();
  cfg.Pin = BOARD_PROBE_TICK_PIN;
  HAL_GPIO_Init(BOARD_PROBE_TICK_PORT, &cfg);
  HAL_GPIO_WritePin(BOARD_PROBE_TICK_PORT, BOARD_PROBE_TICK_PIN, GPIO_PIN_RESET);
}

static bus_status_t plat_adc_read_raw(void *ctx, uint16_t *out_raw)
{
  ADC_HandleTypeDef *hadc = (ADC_HandleTypeDef *)ctx;
  if (hadc == NULL || out_raw == NULL)
  {
    return BUS_ERR_PARAM;
  }

  HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_SET);

  HAL_StatusTypeDef st = HAL_ADC_Start(hadc);
  if (st != HAL_OK)
  {
    HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_RESET);
    return BUS_ERR_IO;
  }

  st = HAL_ADC_PollForConversion(hadc, 50U);
  if (st == HAL_OK)
  {
    *out_raw = (uint16_t)HAL_ADC_GetValue(hadc);
  }
  (void)HAL_ADC_Stop(hadc);

  for (volatile uint32_t i = 0; i < 150U; i++)
  {
    __NOP();
  }

  HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_RESET);
  return (st == HAL_OK) ? BUS_OK : BUS_ERR_TIMEOUT;
}

void platform_adc_bind(adc_if_t *adc_if, ADC_HandleTypeDef *hadc)
{
  if (adc_if == NULL)
  {
    return;
  }
  adc_if->ctx = hadc;
  adc_if->read_raw = plat_adc_read_raw;
}

/* ---------------- USART2 (ЛР4): прийом через переривання, передача під м'ютексом ----------------
 * До старту планувальника вивід блокувальний, як у ЛР3.
 * Після старту:
 *   RX — обробник USART2 кладе кожен байт у чергу s_rx_q (xQueueSendFromISR);
 *   TX — задача передає рядок тим самим блокувальним HAL_UART_Transmit, що й у ЛР3,
 *        але під м'ютексом s_tx_mtx: рядки різних задач не перемішуються.
 * Перша версія передавала байти через чергу TX і переривання TXE; у Wokwi після
 * завантаження вона видавала старий вміст кільцевого буфера замість нових рядків
 * (див. звіт ЛР4, проблема з передачею UART), тому від неї відмовились. */

static UART_HandleTypeDef *s_huart = NULL;
static QueueHandle_t s_rx_q = NULL;
static SemaphoreHandle_t s_tx_mtx = NULL;
static volatile uint32_t s_uart_rx_bytes = 0U; /* прийнято байтів */
static volatile uint32_t s_uart_ore = 0U;      /* спрацювань переповнення приймача */
static volatile uint32_t s_rx_q_drop = 0U;     /* байтів, які не вмістились у чергу RX */
static volatile uint32_t s_rx_q_max = 0U;      /* найбільше заповнення черги RX */

static uint8_t uart_rtos_running(void)
{
  return ((s_tx_mtx != NULL) && (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)) ? 1U : 0U;
}

static void plat_uart_write_str(void *ctx, const char *str)
{
  UART_HandleTypeDef *huart = (UART_HandleTypeDef *)ctx;
  if (huart == NULL || str == NULL)
  {
    return;
  }
  size_t len = strlen(str);
  if (len == 0U)
  {
    return;
  }
  if (uart_rtos_running() == 0U)
  {
    (void)HAL_UART_Transmit(huart, (uint8_t *)str, (uint16_t)len, 100U);
    return;
  }
  (void)xSemaphoreTake(s_tx_mtx, portMAX_DELAY);
  (void)HAL_UART_Transmit(huart, (uint8_t *)str, (uint16_t)len, 100U);
  (void)xSemaphoreGive(s_tx_mtx);
}

static int plat_uart_read_byte(void *ctx, uint8_t *out_byte)
{
  (void)ctx;
  if (out_byte == NULL || s_rx_q == NULL)
  {
    return 0;
  }
  return (xQueueReceive(s_rx_q, out_byte, 0) == pdTRUE) ? 1 : 0;
}

void platform_uart_rtos_init(uint32_t rx_len)
{
  s_rx_q = xQueueCreate(rx_len, sizeof(uint8_t));
  s_tx_mtx = xSemaphoreCreateMutex();
  configASSERT((s_rx_q != NULL) && (s_tx_mtx != NULL));
  if (s_huart != NULL)
  {
    s_huart->Instance->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF;
    s_huart->Instance->CR1 |= USART_CR1_RXNEIE_RXFNEIE;
  }
  /* Пріоритет 2 — вищий за SysTick/EXTI/PendSV (3): байт треба забрати за 86.8 мкс */
  HAL_NVIC_SetPriority(USART2_IRQn, 2U, 0U);
  NVIC_EnableIRQ(USART2_IRQn);
}

void platform_uart_wait_rx(void)
{
  uint8_t b;
  (void)xQueuePeek(s_rx_q, &b, portMAX_DELAY);
}

uint32_t platform_uart_rx_q_drop(void)
{
  return s_rx_q_drop;
}

uint32_t platform_uart_rx_q_max(void)
{
  return s_rx_q_max;
}

void platform_uart_panic_str(const char *str)
{
  /* Аварійний вивід з хуків ядра: без черг і без переривань */
  if (s_huart == NULL || str == NULL)
  {
    return;
  }
  USART_TypeDef *u = s_huart->Instance;
  while (*str != '\0')
  {
    while ((u->ISR & USART_ISR_TXE_TXFNF) == 0U)
    {
    }
    u->TDR = (uint8_t)*str++;
  }
  while ((u->ISR & USART_ISR_TC) == 0U)
  {
  }
}

void USART2_IRQHandler(void)
{
  BaseType_t woken = pdFALSE;
  USART_TypeDef *u = USART2;
  uint32_t isr = u->ISR;

  if ((isr & USART_ISR_ORE) != 0U)
  {
    s_uart_ore++;
  }
  if ((isr & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) != 0U)
  {
    u->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF;
  }
  if ((isr & USART_ISR_RXNE_RXFNE) != 0U)
  {
    uint8_t b = (uint8_t)(u->RDR & 0xFFU);
    s_uart_rx_bytes++;
    if (xQueueSendFromISR(s_rx_q, &b, &woken) != pdTRUE)
    {
      s_rx_q_drop++;
    }
    uint32_t fill = (uint32_t)uxQueueMessagesWaitingFromISR(s_rx_q);
    if (fill > s_rx_q_max)
    {
      s_rx_q_max = fill;
    }
  }
  portYIELD_FROM_ISR(woken);
}

uint32_t platform_uart_rx_bytes(void)
{
  return s_uart_rx_bytes;
}

uint32_t platform_uart_ore_count(void)
{
  return s_uart_ore;
}

void platform_uart_bind(uart_io_t *uart_io, UART_HandleTypeDef *huart)
{
  if (uart_io == NULL)
  {
    return;
  }
  s_huart = huart;
  uart_io->ctx = huart;
  uart_io->write_str = plat_uart_write_str;
  uart_io->read_byte = plat_uart_read_byte;
}

void platform_leds_set(uint8_t arm_on, uint8_t alert_on)
{
  HAL_GPIO_WritePin(BOARD_LED_ARM_PORT, BOARD_LED_ARM_PIN, arm_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(BOARD_LED_ALERT_PORT, BOARD_LED_ALERT_PIN, alert_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

uint8_t platform_btn_read(void)
{
  return (HAL_GPIO_ReadPin(BOARD_BTN_ACTION_PORT, BOARD_BTN_ACTION_PIN) == GPIO_PIN_RESET) ? 1U : 0U;
}

uint32_t platform_tick_ms(void)
{
  return HAL_GetTick();
}

/* ---------------- ЛР3: мітка часу натискання кнопки (EXTI) ---------------- */

#define BTN_QUIET_US 20000U

static volatile uint32_t s_btn_t_press_us = 0U;
static volatile uint32_t s_btn_last_edge_us = 0U;
static volatile uint8_t s_btn_pending = 0U;
static volatile uint8_t s_btn_released = 0U;
static volatile uint32_t s_btn_edges = 0U;

void platform_btn_irq_init(void)
{
  GPIO_InitTypeDef cfg = {0};
  cfg.Pin = BOARD_BTN_ACTION_PIN;
  cfg.Mode = GPIO_MODE_IT_RISING_FALLING;
  cfg.Pull = GPIO_PULLUP;
  cfg.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(BOARD_BTN_ACTION_PORT, &cfg);

  s_btn_last_edge_us = platform_perf_now_us();
  HAL_NVIC_SetPriority(EXTI4_15_IRQn, TICK_INT_PRIORITY, 0);
  NVIC_EnableIRQ(EXTI4_15_IRQn);
}

__attribute__((weak)) void platform_btn_on_press(uint32_t t_press_us)
{
  (void)t_press_us;
}

void EXTI4_15_IRQHandler(void)
{
  /* Лише читання часу: стан годинника головного циклу обробник не змінює */
  uint32_t now = platform_perf_now_us_isr();

  /* Тиша з останнього фронту. Якщо мітка часу виявилась меншою за попередню
   * (крок назад), беззнакова різниця «загорнулась» би в ~4.29e9 і відскок брязкоту
   * зарахувався б як нове натискання — тому від'ємна різниця вважається нулем. */
  int32_t diff = (int32_t)(now - s_btn_last_edge_us);
  uint32_t quiet = (diff > 0) ? (uint32_t)diff : 0U;

  if ((EXTI->FPR1 & BOARD_BTN_ACTION_PIN) != 0U) /* спад: натискання (активний LOW) */
  {
    EXTI->FPR1 = BOARD_BTN_ACTION_PIN;
    s_btn_edges++;
    if (s_btn_pending == 0U && quiet >= BTN_QUIET_US)
    {
      s_btn_t_press_us = now;
      s_btn_released = 0U;
      s_btn_pending = 1U;
      platform_btn_on_press(now); /* ЛР4: розбудити задачу реакції */
    }
    s_btn_last_edge_us = now;
  }
  if ((EXTI->RPR1 & BOARD_BTN_ACTION_PIN) != 0U) /* фронт: кнопку відпущено */
  {
    EXTI->RPR1 = BOARD_BTN_ACTION_PIN;
    s_btn_edges++;
    if (s_btn_pending != 0U)
    {
      s_btn_released = 1U;
    }
    s_btn_last_edge_us = now;
  }
}

uint8_t platform_btn_irq_peek(uint32_t *t_press_us, uint8_t *released)
{
  /* Три змінні змінюються в ISR: читаємо їх узгоджено в критичній секції */
  __disable_irq();
  uint8_t pending = s_btn_pending;
  uint32_t t = s_btn_t_press_us;
  uint8_t rel = s_btn_released;
  __enable_irq();

  if (pending != 0U)
  {
    if (t_press_us != NULL)
    {
      *t_press_us = t;
    }
    if (released != NULL)
    {
      *released = rel;
    }
  }
  return pending;
}

void platform_btn_irq_clear(void)
{
  __disable_irq();
  s_btn_pending = 0U;
  s_btn_released = 0U;
  __enable_irq();
}

uint32_t platform_btn_irq_edges(void)
{
  return s_btn_edges;
}