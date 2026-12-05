#ifndef PLATFORM_PERF_H_
#define PLATFORM_PERF_H_

#include <stdint.h>

/*
 * Часова база для вимірювань ЛР3.
 *
 * На Cortex-M0+ (STM32C031) у блоці DWT немає лічильника тактів CYCCNT.
 * Час у мікросекундах будується з системного таймера ядра SysTick
 * (методичка ЛР3, §3: дозволено «апаратні таймери, SysTick»):
 *   t_us = HAL_GetTick() * 1000 + (LOAD - VAL) / (HCLK / 1 МГц).
 * Ділення замінено множенням зі зсувом, бо на Cortex-M0+ немає апаратного
 * ділення (програмне __aeabi_uidiv підвищувало вартість заміру).
 * Спершу використовувався TIM3 на 1 МГц (§5.2), але в Wokwi його CNT
 * читається немонотонно поблизу переповнення (див. журнал проблем ЛР3).
 *
 * Захисна зона: одразу після перезавантаження VAL переривання SysTick ще не
 * встигло збільшити uwTick (у Wokwi ~2–4 мкс, PENDSTSET у цьому вікні не видно).
 * Якщо читання потрапило в перші PERF_GUARD_US мкс мілісекунди, у головному
 * циклі функція дозволяє переривання і чекає виходу із зони, після чого бере
 * узгоджене значення uwTick. Повертається час початкового моменту читання.
 *
 * Читання, менші за попереднє, рахуються (glitches) і обрізаються до
 * попереднього значення — час лишається монотонним. Перші
 * PERF_GLITCH_LOG_SIZE збоїв зберігаються з сирими значеннями для аналізу.
 *
 * Спільні дані: стан монотонного годинника (останнє значення) змінює лише
 * головний цикл через platform_perf_now_us(). Обробники переривань беруть час
 * через platform_perf_now_us_isr(), яка цей стан лише читає.
 *
 * ЛР4 (FreeRTOS): SysTick налаштовує ядро з тим самим періодом 1 мс (48 000 тактів),
 * HAL_IncTick() і platform_perf_poll() лишаються в SysTick_Handler, тому часова
 * база і всі вимірювання ЛР3 працюють без змін. Задачі читають час через
 * platform_perf_now_us() (критична секція PRIMASK, як і в ядрі на Cortex-M0+).
 * Множення (LOAD - VAL) * s_mul вміщується в 32 біти до періоду SysTick 2 мс
 * (configTICK_RATE_HZ >= 500).
 *
 * Результат: 32-бітний час у мікросекундах, переповнення раз на ~71.6 хв.
 * Різниця двох беззнакових значень (t1 - t0) коректна і після одного
 * переповнення — так само, як для DWT->CYCCNT.
 */

#define PERF_GLITCH_LOG_SIZE 8U

typedef struct
{
    uint32_t prev_ms;  /* мілісекунди останнього прийнятого читання */
    uint32_t prev_sub; /* мікросекунди всередині мілісекунди, 0..999 */
    uint32_t ms;       /* мілісекунди збійного читання (з урахуванням adj) */
    uint32_t sub;      /* мікросекунди збійного читання, 0..999 */
    uint32_t back;     /* фактичний крок назад: s_last_us - now, мкс */
    uint8_t adj;       /* 0 — без поправки, 1 — PENDSTSET, 2 — очікування в зоні, 3 — поправка в ISR */
    uint8_t isr;       /* 1 — збійне читання в контексті переривання */
    uint8_t prev_isr;  /* 1 — попереднє прийняте читання було в перериванні */
} perf_glitch_t;

void platform_perf_init(void);
uint32_t platform_perf_now_us(void);        /* лише з головного циклу */
uint32_t platform_perf_now_us_isr(void);    /* з обробників переривань: стан не змінює */
void platform_perf_poll(void);              /* з SysTick_Handler: лише вимір фази переривання */
uint32_t platform_perf_rt_counter(void);    /* ЛР4: лічильник run-time stats і trace (ISR-безпечний) */
uint32_t platform_perf_reads(void);         /* загальна кількість читань часу */
uint32_t platform_perf_glitches(void);      /* скільки разів час «пішов назад» */
uint32_t platform_perf_glitch_max_us(void); /* найбільший крок назад, мкс */
uint32_t platform_perf_glitch_isr(void);    /* скільки з них сталося в перериванні */
uint32_t platform_perf_guard_hits(void);    /* скільки читань потрапило в захисну зону */
uint32_t platform_perf_glitch_log(const perf_glitch_t **out);
void platform_perf_tick_phase(uint32_t *n, int32_t *min_us, int32_t *max_us);

#endif /* PLATFORM_PERF_H_ */