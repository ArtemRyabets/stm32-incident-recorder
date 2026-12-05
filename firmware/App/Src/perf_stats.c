#include "perf_stats.h"
#include <stdio.h>

void perf_stat_init(perf_stat_t *s, const char *name)
{
    if (s == NULL)
    {
        return;
    }
    s->name = name;
    s->count = 0U;
    s->min_us = 0U;
    s->max_us = 0U;
    s->sum_us = 0U;
}

void perf_stat_add(perf_stat_t *s, uint32_t dt_us)
{
    if (s == NULL)
    {
        return;
    }
    if (s->count == 0U || dt_us < s->min_us)
    {
        s->min_us = dt_us;
    }
    if (dt_us > s->max_us)
    {
        s->max_us = dt_us;
    }
    s->sum_us += dt_us;
    s->count++;
}

uint32_t perf_stat_avg_us(const perf_stat_t *s)
{
    if (s == NULL || s->count == 0U)
    {
        return 0U;
    }
    return (uint32_t)(s->sum_us / s->count);
}

int perf_stat_format(const perf_stat_t *s, char *buf, size_t len)
{
    if (s == NULL || buf == NULL || len == 0U)
    {
        return -1;
    }
    return snprintf(buf, len, "STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu\r\n",
                    (s->name != NULL) ? s->name : "?",
                    (unsigned long)s->count, (unsigned long)s->min_us,
                    (unsigned long)perf_stat_avg_us(s), (unsigned long)s->max_us);
}

void perf_period_init(perf_period_t *p, const char *name, uint32_t period_us)
{
    if (p == NULL)
    {
        return;
    }
    p->name = name;
    p->period_us = period_us;
    p->prev_us = 0U;
    p->has_prev = 0U;
    p->count = 0U;
    p->jit_min_us = 0;
    p->jit_max_us = 0;
    p->jit_min_at_us = 0U;
    p->jit_max_at_us = 0U;
    p->missed = 0U;
}

void perf_period_mark(perf_period_t *p, uint32_t now_us)
{
    if (p == NULL)
    {
        return;
    }
    if (p->has_prev != 0U)
    {
        uint32_t dt_us = now_us - p->prev_us; /* коректно і після переповнення */
        int32_t jitter = (int32_t)dt_us - (int32_t)p->period_us;
        if (p->count == 0U || jitter < p->jit_min_us)
        {
            p->jit_min_us = jitter;
            p->jit_min_at_us = now_us;
        }
        if (p->count == 0U || jitter > p->jit_max_us)
        {
            p->jit_max_us = jitter;
            p->jit_max_at_us = now_us;
        }
        if (dt_us > 2U * p->period_us)
        {
            p->missed++;
        }
        p->count++;
    }
    p->prev_us = now_us;
    p->has_prev = 1U;
}

int perf_period_format(const perf_period_t *p, char *buf, size_t len)
{
    if (p == NULL || buf == NULL || len == 0U)
    {
        return -1;
    }
    return snprintf(buf, len, "JIT name=%s period_us=%lu n=%lu min_us=%ld max_us=%ld missed=%lu\r\n",
                    (p->name != NULL) ? p->name : "?",
                    (unsigned long)p->period_us, (unsigned long)p->count,
                    (long)p->jit_min_us, (long)p->jit_max_us, (unsigned long)p->missed);
}

void perf_load_init(perf_load_t *l, uint32_t window_us, uint32_t now_us)
{
    if (l == NULL)
    {
        return;
    }
    l->window_us = window_us;
    l->window_start_us = now_us;
    l->busy_us = 0U;
    l->windows = 0U;
    l->last_pct = 0U;
    l->min_pct = 0U;
    l->max_pct = 0U;
}

void perf_load_add_busy(perf_load_t *l, uint32_t busy_us)
{
    if (l != NULL)
    {
        l->busy_us += busy_us;
    }
}

uint8_t perf_load_update(perf_load_t *l, uint32_t now_us)
{
    if (l == NULL || l->window_us == 0U)
    {
        return 0U;
    }
    uint32_t elapsed = now_us - l->window_start_us;
    if (elapsed < l->window_us)
    {
        return 0U;
    }
    uint32_t pct = (uint32_t)(((uint64_t)l->busy_us * 100U) / elapsed);
    if (pct > 100U)
    {
        pct = 100U;
    }
    l->last_pct = pct;
    if (l->windows == 0U || pct < l->min_pct)
    {
        l->min_pct = pct;
    }
    if (l->windows == 0U || pct > l->max_pct)
    {
        l->max_pct = pct;
    }
    l->windows++;
    l->busy_us = 0U;
    l->window_start_us = now_us;
    return 1U;
}

int perf_load_format(const perf_load_t *l, char *buf, size_t len)
{
    if (l == NULL || buf == NULL || len == 0U)
    {
        return -1;
    }
    return snprintf(buf, len, "LOAD window_us=%lu n=%lu last_pct=%lu min_pct=%lu max_pct=%lu\r\n",
                    (unsigned long)l->window_us, (unsigned long)l->windows,
                    (unsigned long)l->last_pct, (unsigned long)l->min_pct,
                    (unsigned long)l->max_pct);
}