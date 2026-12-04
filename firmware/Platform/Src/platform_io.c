#include "platform_io.h"
#include "board_pins.h"
#include <stddef.h>
#include <string.h>

void platform_io_init(void)
{
  __HAL_RCC_GPIOA_CLK_ENABLE();

  GPIO_InitTypeDef cfg = {0};
  cfg.Pin   = BOARD_DBG_ADC_PIN;
  cfg.Mode  = GPIO_MODE_OUTPUT_PP;
  cfg.Pull  = GPIO_NOPULL;
  cfg.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(BOARD_DBG_ADC_PORT, &cfg);
  HAL_GPIO_WritePin(BOARD_DBG_ADC_PORT, BOARD_DBG_ADC_PIN, GPIO_PIN_RESET);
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
  adc_if->ctx      = hadc;
  adc_if->read_raw = plat_adc_read_raw;
}

static void plat_uart_write_str(void *ctx, const char *str)
{
  UART_HandleTypeDef *huart = (UART_HandleTypeDef *)ctx;
  if (huart == NULL || str == NULL)
  {
    return;
  }
  size_t len = strlen(str);
  if (len > 0U)
  {
    (void)HAL_UART_Transmit(huart, (uint8_t *)str, (uint16_t)len, 100U);
  }
}

static int plat_uart_read_byte(void *ctx, uint8_t *out_byte)
{
  UART_HandleTypeDef *huart = (UART_HandleTypeDef *)ctx;
  if (huart == NULL || out_byte == NULL)
  {
    return 0;
  }
  uint32_t isr = huart->Instance->ISR;
  if ((isr & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) != 0U)
  {
    huart->Instance->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF;
  }
  if ((huart->Instance->ISR & USART_ISR_RXNE_RXFNE) != 0U)
  {
    *out_byte = (uint8_t)(huart->Instance->RDR & 0xFFU);
    return 1;
  }
  return 0;
}

void platform_uart_bind(uart_io_t *uart_io, UART_HandleTypeDef *huart)
{
  if (uart_io == NULL)
  {
    return;
  }
  uart_io->ctx       = huart;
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