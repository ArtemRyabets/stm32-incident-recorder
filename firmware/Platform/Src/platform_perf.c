#include "platform_perf.h"
#include "stm32c0xx_hal.h"

#define PERF_MUL_SHIFT 21U
#define PERF_GUARD_US 50U /* захисна зона після перезавантаження SysTick, мкс; ЛР5: TICKPHASE max 44 мкс > 20 */

static volatile uint32_t s_last_us = 0U;       /* останнє повернуте значення */
static volatile uint32_t s_last_ms = 0U;       /* його мілісекундна частина */
static volatile uint32_t s_last_sub = 0U;      /* його мікросекундна частина */
static volatile uint8_t s_last_isr = 0U;       /* його записало переривання */
static volatile uint32_t s_reads = 0U;         /* усі читання часу */
static volatile uint32_t s_glitches = 0U;      /* спроби повернути менше значення */
static volatile uint32_t s_glitch_max_us = 0U; /* найбільший крок назад */
static volatile uint32_t s_glitch_isr = 0U;    /* збої, виявлені в контексті ISR */
static volatile uint32_t s_guard_hits = 0U;    /* читання в захисній зоні */
static perf_glitch_t s_glog[PERF_GLITCH_LOG_SIZE];
static volatile uint32_t s_glog_n = 0U;

/* Фаза обробника SysTick відносно перезавантаження VAL, мкс:
 * 0 — точно на перезавантаженні, > 0 — пізніше, < 0 — раніше. */
static volatile uint32_t s_phase_n = 0U;
static volatile int32_t s_phase_min = 0;
static volatile int32_t s_phase_max = 0;

static uint32_t s_mul = 43691U;                      /* ceil(2^21 / 48) для HCLK = 48 МГц */
static uint32_t s_guard_ticks = PERF_GUARD_US * 48U; /* захисна зона в тактах SysTick */

void platform_perf_init(void)
{
    /* SysTick уже налаштовано HAL (1 мс, тактування від HCLK) */
    uint32_t ticks_per_us = SystemCoreClock / 1000000U;

    /* x / ticks_per_us == (x * s_mul) >> 21 для x < 1000 * ticks_per_us;
     * добуток не перевищує ~2.1e9 і вміщується в uint32_t */
    s_mul = ((1UL << PERF_MUL_SHIFT) + ticks_per_us - 1U) / ticks_per_us;
    s_guard_ticks = PERF_GUARD_US * ticks_per_us;
    s_last_us = 0U;
    s_last_ms = 0U;
    s_last_sub = 0U;
    s_last_isr = 0U;
    s_reads = 0U;
    s_glitches = 0U;
    s_glitch_max_us = 0U;
    s_glitch_isr = 0U;
    s_guard_hits = 0U;
    s_glog_n = 0U;
    s_phase_n = 0U;
    s_phase_min = 0;
    s_phase_max = 0;
}

void platform_perf_poll(void)
{
    /* Діагностика: на скільки мікросекунд після (або до) перезавантаження VAL
     * виконується обробник SysTick. На кристалі очікується ~0. */
    uint32_t load = SysTick->LOAD;
    uint32_t val = SysTick->VAL;
    int32_t e = (int32_t)(((load - val) * s_mul) >> PERF_MUL_SHIFT);
    /* ЛР4: період SysTick задає FreeRTOS (configTICK_RATE_HZ), тому береться з LOAD */
    int32_t period = (int32_t)(((load + 1U) * s_mul) >> PERF_MUL_SHIFT);

    if (e >= (period / 2))
    {
        e -= period; /* обробник виконався до перезавантаження */
    }

    if (s_phase_n == 0U)
    {
        s_phase_min = e;
        s_phase_max = e;
    }
    else
    {
        if (e < s_phase_min)
        {
            s_phase_min = e;
        }
        if (e > s_phase_max)
        {
            s_phase_max = e;
        }
    }
    s_phase_n++;
}

uint32_t platform_perf_now_us(void)
{
    /* Чекати виходу із захисної зони можна лише в головному циклі
     * з дозволеними перериваннями (інакше SysTick_Handler не виконається). */
    uint32_t primask = __get_PRIMASK();
    uint8_t in_isr = (__get_IPSR() != 0U) ? 1U : 0U;
    uint8_t can_wait = ((primask == 0U) && (in_isr == 0U)) ? 1U : 0U;

    /* Критична секція: мілісекунди (uwTick) і VAL мають бути прочитані узгоджено. */
    __disable_irq();

    uint32_t ms = HAL_GetTick();
    uint32_t load = SysTick->LOAD;
    uint32_t val = SysTick->VAL;
    uint32_t ticks = load - val; /* тактів від початку поточної мілісекунди */
    uint32_t sub = (ticks * s_mul) >> PERF_MUL_SHIFT;
    uint8_t adj = 0U;

    if (((SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) != 0U) && (val > (load / 2U)))
    {
        /* Запит SysTick уже видно, а uwTick ще не збільшено */
        ms++;
        adj = 1U;
    }
    else if (ticks < s_guard_ticks)
    {
        /* Захисна зона: uwTick може ще не відповідати VAL */
        s_guard_hits++;
        if (can_wait != 0U)
        {
            __enable_irq();
            while ((load - SysTick->VAL) < s_guard_ticks)
            {
                /* чекаємо виходу із зони; обробник SysTick встигає збільшити uwTick */
            }
            __disable_irq();
            ms = HAL_GetTick(); /* мілісекунда того самого періоду, тепер узгоджена */
            adj = 2U;
        }
        else if ((ms == s_last_ms) && (s_last_sub > sub))
        {
            /* Чекати не можна: у цій мілісекунді вже було пізніше
             * читання, отже uwTick відстає — врахувати мілісекунду. */
            ms++;
            adj = 3U;
        }
    }

    uint32_t now = (ms * 1000U) + sub;

    s_reads++;

    /* Контроль монотонності: час не може йти назад */
    if ((int32_t)(now - s_last_us) < 0)
    {
        uint32_t back = s_last_us - now;

        s_glitches++;
        if (back > s_glitch_max_us)
        {
            s_glitch_max_us = back;
        }
        if (in_isr != 0U)
        {
            s_glitch_isr++;
        }
        if (s_glog_n < PERF_GLITCH_LOG_SIZE)
        {
            s_glog[s_glog_n].prev_ms = s_last_ms;
            s_glog[s_glog_n].prev_sub = s_last_sub;
            s_glog[s_glog_n].ms = ms;
            s_glog[s_glog_n].sub = sub;
            s_glog[s_glog_n].back = back;
            s_glog[s_glog_n].adj = adj;
            s_glog[s_glog_n].isr = in_isr;
            s_glog[s_glog_n].prev_isr = s_last_isr;
            s_glog_n++;
        }
        now = s_last_us;
    }
    else
    {
        s_last_us = now;
        s_last_ms = ms;
        s_last_sub = sub;
        s_last_isr = in_isr;
    }

    __set_PRIMASK(primask);
    return now;
}

uint32_t platform_perf_now_us_isr(void)
{
    /* Мітка часу для обробника переривання. Стан монотонного годинника
     * (s_last_*) лише читається — його змінює тільки головний цикл.
     * Чекати виходу із захисної зони тут не можна: SysTick не виконається,
     * поки працює обробник з тим самим пріоритетом. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();

    uint32_t ms = HAL_GetTick();
    uint32_t load = SysTick->LOAD;
    uint32_t val = SysTick->VAL;
    uint32_t ticks = load - val;
    uint32_t sub = (ticks * s_mul) >> PERF_MUL_SHIFT;

    if (((SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) != 0U) && (val > (load / 2U)))
    {
        ms++;
    }
    else if ((ticks < s_guard_ticks) && (ms == s_last_ms) && (s_last_sub > sub))
    {
        ms++; /* у цій мілісекунді вже було пізніше читання циклу: uwTick відстає */
    }

    __set_PRIMASK(primask);
    return (ms * 1000U) + sub;
}

uint32_t platform_perf_rt_counter(void)
{
    /* ЛР4: лічильник для run-time stats FreeRTOS і trace-макросу. Викликається
     * ядром у PendSV / SysTick і з задач, тому стан годинника не змінює. */
    return platform_perf_now_us_isr();
}

uint32_t platform_perf_reads(void)
{
    return s_reads;
}

uint32_t platform_perf_glitches(void)
{
    return s_glitches;
}

uint32_t platform_perf_glitch_max_us(void)
{
    return s_glitch_max_us;
}

uint32_t platform_perf_glitch_isr(void)
{
    return s_glitch_isr;
}

uint32_t platform_perf_guard_hits(void)
{
    return s_guard_hits;
}

uint32_t platform_perf_glitch_log(const perf_glitch_t **out)
{
    *out = s_glog;
    return s_glog_n;
}

void platform_perf_tick_phase(uint32_t *n, int32_t *min_us, int32_t *max_us)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    *n = s_phase_n;
    *min_us = s_phase_min;
    *max_us = s_phase_max;
    __set_PRIMASK(primask);
}