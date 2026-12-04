#include "unity.h"
#include "perf_stats.h"
#include <string.h>

void test_perf_stat_min_avg_max_and_format(void)
{
    perf_stat_t s;
    perf_stat_init(&s, "imu");
    TEST_ASSERT_EQUAL_UINT32(0U, perf_stat_avg_us(&s));

    perf_stat_add(&s, 200U);
    perf_stat_add(&s, 100U);
    perf_stat_add(&s, 600U);
    TEST_ASSERT_EQUAL_UINT32(3U, s.count);
    TEST_ASSERT_EQUAL_UINT32(100U, s.min_us);
    TEST_ASSERT_EQUAL_UINT32(600U, s.max_us);
    TEST_ASSERT_EQUAL_UINT32(300U, perf_stat_avg_us(&s));

    char buf[96];
    perf_stat_format(&s, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("STAT name=imu n=3 min_us=100 avg_us=300 max_us=600\r\n", buf);
}

void test_perf_period_jitter_missed_and_wraparound(void)
{
    perf_period_t p;
    perf_period_init(&p, "tick", 200000U);

    /* Перший виклик лише запам'ятовує момент */
    perf_period_mark(&p, 1000000U);
    TEST_ASSERT_EQUAL_UINT32(0U, p.count);

    perf_period_mark(&p, 1200050U); /* +50 мкс */
    perf_period_mark(&p, 1399980U); /* -70 мкс */
    perf_period_mark(&p, 1900000U); /* 500 мс > 2 періодів — пропуск */
    TEST_ASSERT_EQUAL_UINT32(3U, p.count);
    TEST_ASSERT_EQUAL_INT32(-70, p.jit_min_us);
    TEST_ASSERT_EQUAL_INT32(300020, p.jit_max_us);
    TEST_ASSERT_EQUAL_UINT32(1U, p.missed);
    TEST_ASSERT_EQUAL_UINT32(1399980U, p.jit_min_at_us); /* момент мінімального джитера */
    TEST_ASSERT_EQUAL_UINT32(1900000U, p.jit_max_at_us); /* момент максимального джитера */

    /* Перехід 32-бітного лічильника через нуль: інтервал усе одно 200 мс */
    perf_period_t w;
    perf_period_init(&w, "wrap", 200000U);
    perf_period_mark(&w, 0xFFFFFFFFU - 99999U);
    perf_period_mark(&w, 100000U);
    TEST_ASSERT_EQUAL_INT32(0, w.jit_min_us);
    TEST_ASSERT_EQUAL_UINT32(0U, w.missed);

    char buf[96];
    perf_period_format(&p, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("JIT name=tick period_us=200000 n=3 min_us=-70 max_us=300020 missed=1\r\n", buf);
}

void test_perf_load_window_percent(void)
{
    perf_load_t l;
    perf_load_init(&l, 1000000U, 0U);

    perf_load_add_busy(&l, 250000U);
    TEST_ASSERT_EQUAL_UINT8(0U, perf_load_update(&l, 999999U)); /* вікно ще не минуло */
    TEST_ASSERT_EQUAL_UINT8(1U, perf_load_update(&l, 1000000U));
    TEST_ASSERT_EQUAL_UINT32(25U, l.last_pct);

    perf_load_add_busy(&l, 900000U);
    TEST_ASSERT_EQUAL_UINT8(1U, perf_load_update(&l, 2000000U));
    TEST_ASSERT_EQUAL_UINT32(90U, l.last_pct);
    TEST_ASSERT_EQUAL_UINT32(25U, l.min_pct);
    TEST_ASSERT_EQUAL_UINT32(90U, l.max_pct);
    TEST_ASSERT_EQUAL_UINT32(2U, l.windows);

    char buf[96];
    perf_load_format(&l, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("LOAD window_us=1000000 n=2 last_pct=90 min_pct=25 max_pct=90\r\n", buf);
}