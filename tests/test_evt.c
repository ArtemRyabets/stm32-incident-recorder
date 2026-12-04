#include "unity.h"
#include "fake_bus.h"
#include "evt_log.h"
#include <string.h>

void test_evt_log_dump_format_and_order(void)
{
    evt_log_t log;
    fake_uart_t fuart;
    uart_io_t io;

    evt_log_init(&log);
    evt_log_add(&log, EVT_BTN_PRESS, 1000U);
    evt_log_add(&log, EVT_BTN_ACCEPT, 151000U);
    evt_log_add(&log, EVT_LED_UPDATE, 153500U);
    evt_log_add(&log, EVT_COUNT, 999U);          /* невідомий id — ігнорується */
    TEST_ASSERT_EQUAL_UINT32(3U, log.count);

    fake_uart_reset(&fuart, &io, "");
    evt_log_dump(&log, &io, "5c7e4c0");
    TEST_ASSERT_EQUAL_STRING(
        "EVTLOG fw=5c7e4c0 n=3 dropped=0\r\n"
        "EVT t_us=1000 name=btn_press\r\n"
        "EVT t_us=151000 name=btn_accept\r\n"
        "EVT t_us=153500 name=led_update\r\n",
        fuart.tx_buf);
}

void test_evt_log_ring_overwrites_oldest(void)
{
    evt_log_t log;
    evt_log_init(&log);

    /* EVT_LOG_SIZE + 2 записи: два найстаріші мають бути перезаписані */
    for (uint32_t i = 0U; i < EVT_LOG_SIZE + 2U; i++)
    {
        evt_log_add(&log, EVT_ALERT, i);
    }
    TEST_ASSERT_EQUAL_UINT32(EVT_LOG_SIZE, log.count);
    TEST_ASSERT_EQUAL_UINT32(2U, log.dropped);

    /* Найстаріший запис, що лишився, має мітку 2, найновіший — EVT_LOG_SIZE + 1 */
    uint32_t oldest = (log.head + EVT_LOG_SIZE - log.count) % EVT_LOG_SIZE;
    TEST_ASSERT_EQUAL_UINT32(2U, log.buf[oldest].t_us);
    uint32_t newest = (log.head + EVT_LOG_SIZE - 1U) % EVT_LOG_SIZE;
    TEST_ASSERT_EQUAL_UINT32(EVT_LOG_SIZE + 1U, log.buf[newest].t_us);

    TEST_ASSERT_EQUAL_STRING("oled_done", evt_name(EVT_OLED_DONE));
    TEST_ASSERT_EQUAL_STRING("unknown", evt_name(EVT_COUNT));
}