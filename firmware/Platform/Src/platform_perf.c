#include "platform_perf.h"
#include "stm32c0xx_hal.h"

/* Кількість переповнень 16-бітного TIM3 (старші 16 біт часу). */
static volatile uint32_t s_overflows = 0U;

void platform_perf_init(void)
{
  __HAL_RCC_TIM3_CLK_ENABLE();

  TIM3->CR1 = 0U;
  /* TIM3 тактується від PCLK = 48 МГц (APB1 /1), тому PSC = 48 - 1 дає 1 МГц */
  TIM3->PSC = (SystemCoreClock / 1000000U) - 1U;
  TIM3->ARR = 0xFFFFU;
  TIM3->CNT = 0U;
  TIM3->EGR = TIM_EGR_UG;        /* завантажити PSC негайно */
  TIM3->SR = 0U;                 /* UG виставляє UIF — скинути */
  TIM3->DIER = TIM_DIER_UIE;

  s_overflows = 0U;

  NVIC_SetPriority(TIM3_IRQn, 0U);
  NVIC_EnableIRQ(TIM3_IRQn);

  TIM3->CR1 = TIM_CR1_CEN;
}

void TIM3_IRQHandler(void)
{
  if ((TIM3->SR & TIM_SR_UIF) != 0U)
  {
    TIM3->SR = ~TIM_SR_UIF;      /* rc_w0: запис 0 скидає лише UIF */
    s_overflows++;
  }
}

uint32_t platform_perf_now_us(void)
{
  uint32_t hi;
  uint32_t lo;

  /* Читаємо старшу і молодшу частини узгоджено: якщо між читаннями
   * спрацювало переривання переповнення, повторюємо. */
  do
  {
    hi = s_overflows;
    lo = TIM3->CNT;
  } while (hi != s_overflows);

  /* Лічильник уже перейшов через 0xFFFF, а переривання ще не встигло
   * обробитися (наприклад, виклик із вимкненими перериваннями). */
  if (((TIM3->SR & TIM_SR_UIF) != 0U) && (lo < 0x8000U))
  {
    hi++;
  }

  return (hi << 16) | (lo & 0xFFFFU);
}

uint32_t platform_perf_overflows(void)
{
  return s_overflows;
}