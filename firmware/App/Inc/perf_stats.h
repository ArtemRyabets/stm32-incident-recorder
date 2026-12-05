#ifndef APP_PERF_STATS_H_
#define APP_PERF_STATS_H_

#include <stddef.h>
#include <stdint.h>

/*
 * Статистика вимірювань ЛР3 (методичка, §5.1).
 * Модуль не залежить від HAL: час у мікросекундах передає викликач
 * (на платі — platform_perf_now_us(), у тестах — будь-які числа).
 */

/* Час виконання задачі: min / avg / max за n запусків. */
typedef struct
{
    const char *name;
    uint32_t count;
    uint32_t min_us;
    uint32_t max_us;
    uint64_t sum_us;
} perf_stat_t;

/* Джитер періодичної задачі: відхилення фактичного інтервалу від заданого. */
typedef struct
{
    const char *name;
    uint32_t period_us;
    uint32_t prev_us;
    uint8_t has_prev;
    uint32_t count; /* кількість виміряних інтервалів */
    int32_t jit_min_us;
    int32_t jit_max_us;
    uint32_t jit_min_at_us; /* момент (now_us) кінця інтервалу з мінімальним джитером */
    uint32_t jit_max_at_us; /* момент (now_us) кінця інтервалу з максимальним джитером */
    uint32_t missed;        /* інтервал > 2 періодів — пропущений запуск */
} perf_period_t;

/* Завантаження CPU у вікні фіксованої тривалості. */
typedef struct
{
    uint32_t window_us;
    uint32_t window_start_us;
    uint32_t busy_us;
    uint32_t windows; /* кількість завершених вікон */
    uint32_t last_pct;
    uint32_t min_pct;
    uint32_t max_pct;
} perf_load_t;

void perf_stat_init(perf_stat_t *s, const char *name);
void perf_stat_add(perf_stat_t *s, uint32_t dt_us);
uint32_t perf_stat_avg_us(const perf_stat_t *s);
int perf_stat_format(const perf_stat_t *s, char *buf, size_t len);

void perf_period_init(perf_period_t *p, const char *name, uint32_t period_us);
void perf_period_mark(perf_period_t *p, uint32_t now_us);
int perf_period_format(const perf_period_t *p, char *buf, size_t len);

void perf_load_init(perf_load_t *l, uint32_t window_us, uint32_t now_us);
void perf_load_add_busy(perf_load_t *l, uint32_t busy_us);
/* Повертає 1, якщо вікно завершилось і last_pct оновлено. */
uint8_t perf_load_update(perf_load_t *l, uint32_t now_us);
int perf_load_format(const perf_load_t *l, char *buf, size_t len);

#endif /* APP_PERF_STATS_H_ */