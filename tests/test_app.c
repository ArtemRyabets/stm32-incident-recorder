#include "unity.h"
#include "fake_bus.h"
#include "recorder.h"
#include "cli.h"
#include "selftest.h"
#include <string.h>

static uint32_t g_cb_selftest_cnt;
static uint32_t g_cb_nack_cnt;

static void stub_on_selftest(void *ctx)
{
    (void)ctx;
    g_cb_selftest_cnt++;
}
static void stub_on_nack(void *ctx)
{
    (void)ctx;
    g_cb_nack_cnt++;
}

void test_recorder_fsm_triggers_and_debounce(void)
{
    Recorder r;
    rec_init(&r);
    TEST_ASSERT_EQUAL_INT(REC_STATE_DISARMED, r.state);
    TEST_ASSERT_NULL(rec_get_last_event(&r));

    /* Press button at t=500 -> ARMED */
    TEST_ASSERT_EQUAL_UINT8(0U, rec_step(&r, 500U, 0, 0, 16384, 1000U, 1U));
    TEST_ASSERT_EQUAL_INT(REC_STATE_ARMED, r.state);

    /* Release at t=550, fast bounce press at t=600 (< 250 ms) must be ignored */
    (void)rec_step(&r, 550U, 0, 0, 16384, 1000U, 0U);
    (void)rec_step(&r, 600U, 0, 0, 16384, 1000U, 1U);
    TEST_ASSERT_EQUAL_INT(REC_STATE_ARMED, r.state);
    (void)rec_step(&r, 650U, 0, 0, 16384, 1000U, 0U);

    /* Shock trigger */
    TEST_ASSERT_EQUAL_UINT8(1U, rec_step(&r, 900U, 5000, 0, 16384, 1000U, 0U));
    TEST_ASSERT_EQUAL_INT(REC_STATE_ALERT, r.state);
    const RecEvent *ev = rec_get_last_event(&r);
    TEST_ASSERT_NOT_NULL(ev);
    TEST_ASSERT_EQUAL_INT(REC_TRIG_SHOCK, ev->trigger);
    TEST_ASSERT_EQUAL_UINT16(1U, ev->id);

    /* Ack via button after debounce window -> ARMED */
    (void)rec_step(&r, 1200U, 0, 0, 16384, 1000U, 1U);
    TEST_ASSERT_EQUAL_INT(REC_STATE_ARMED, r.state);
    (void)rec_step(&r, 1300U, 0, 0, 16384, 1000U, 0U);

    /* Both shock + light trigger */
    TEST_ASSERT_EQUAL_UINT8(1U, rec_step(&r, 1500U, 6000, 0, 16384, 1500U, 0U));
    TEST_ASSERT_EQUAL_INT(REC_TRIG_BOTH, rec_get_last_event(&r)->trigger);
}

void test_recorder_ring_buffer_wrap_and_clear(void)
{
    Recorder r;
    rec_init(&r);

    for (uint16_t i = 0U; i < 20U; i++)
    {
        rec_arm(&r, 0, 0, 16384, 1000U);
        TEST_ASSERT_EQUAL_UINT8(1U, rec_step(&r, 1000U + (uint32_t)i * 300U, 0, 0, 16384, 1600U, 0U));
    }

    TEST_ASSERT_EQUAL_UINT16(20U, r.total_events);
    TEST_ASSERT_EQUAL_UINT8(REC_LOG_CAPACITY, r.log_count);
    TEST_ASSERT_EQUAL_UINT16(20U, rec_get_last_event(&r)->id);

    rec_clear_log(&r);
    TEST_ASSERT_EQUAL_UINT8(0U, r.log_count);
    TEST_ASSERT_NULL(rec_get_last_event(&r));
}

void test_selftest_pass_fail_and_diag_nack(void)
{
    fake_i2c_t fi2c;
    fake_adc_t fadc;
    fake_uart_t fuart;
    i2c_bus_t bus;
    adc_if_t adc;
    uart_io_t io;
    mpu6050_t mpu;
    ssd1306_t oled;
    ldr_t ldr;
    SelftestReport rep;

    fake_i2c_reset(&fi2c, &bus);
    fi2c.regs[MPU6050_REG_WHO_AM_I] = 0x68U;
    /* Resting accel: (0, 0, 16384) -> 0x00,0x00, 0x00,0x00, 0x40,0x00 */
    fi2c.regs[MPU6050_REG_ACCEL_XOUT_H + 4] = 0x40U;
    fake_adc_reset(&fadc, &adc, 1001U);
    fake_uart_reset(&fuart, &io, "");

    TEST_ASSERT_EQUAL_INT(BUS_OK, mpu6050_init(&mpu, &bus, 0x68U, NULL));
    TEST_ASSERT_EQUAL_INT(BUS_OK, ssd1306_init(&oled, &bus, 0x3CU));
    TEST_ASSERT_EQUAL_INT(BUS_OK, ldr_init(&ldr, &adc, 3300U));

    TEST_ASSERT_EQUAL_UINT8(1U, selftest_run(&mpu, &oled, &ldr, &io, &rep));
    TEST_ASSERT_EQUAL_UINT8(1U, rep.all_passed);
    TEST_ASSERT_EQUAL_UINT32(1000U, rep.mpu_mg.mag_mg);
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "[SELFTEST] RESULT=PASS"));

    /* Fail case: saturated X axis (32767 -> mag_mg=2236 > 1150) */
    fi2c.regs[MPU6050_REG_ACCEL_XOUT_H + 0] = 0x7FU;
    fi2c.regs[MPU6050_REG_ACCEL_XOUT_H + 1] = 0xFFU;
    fake_uart_reset(&fuart, &io, "");
    TEST_ASSERT_EQUAL_UINT8(0U, selftest_run(&mpu, &oled, &ldr, &io, &rep));
    TEST_ASSERT_EQUAL_UINT8(0U, rep.mpu_ok);
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "[SELFTEST] RESULT=FAIL"));

    /* Intentional NACK diagnostic */
    fi2c.nack_addr7 = 0x69U;
    fake_uart_reset(&fuart, &io, "");
    TEST_ASSERT_EQUAL_INT(BUS_ERR_NACK, selftest_diag_nack(&bus, &io, 0x69U));
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "result=NACK (-1)"));
}

void test_cli_commands_callbacks_and_validation(void)
{
    fake_uart_t fuart;
    uart_io_t io;
    Recorder r;
    Cli cli;
    CliCallbacks cb = {NULL, stub_on_selftest, stub_on_nack, NULL, NULL, NULL};

    g_cb_selftest_cnt = 0U;
    g_cb_nack_cnt = 0U;
    rec_init(&r);

    /* Test backspace editing ("hexl\b\blp"), set light, arm, selftest, diag nack, bad cmd */
    fake_uart_reset(&fuart, &io,
                    "hexl\b\blp\r"
                    "set light 150\r"
                    "set light 9999\r"
                    "arm\r"
                    "status\r"
                    "selftest\r"
                    "diag nack\r"
                    "bogus\r");
    cli_init(&cli, &io, &cb);
    cli_poll(&cli, &r, 1234U, 0, 0, 16384, 1001U);

    TEST_ASSERT_EQUAL_UINT16(150U, r.light_thresh);
    TEST_ASSERT_EQUAL_INT(REC_STATE_ARMED, r.state);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cb_selftest_cnt);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cb_nack_cnt);
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "Commands:"));
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "ERR: expected 50..4000"));
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "State=ARMED"));
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "Unknown command"));
}

static uint32_t g_cb_stats_cnt;
static uint8_t g_cb_stats_reset;

static uint32_t g_cb_cmd_cnt;

static uint8_t stub_on_command(void *ctx, const char *cmd)
{
    (void)ctx;
    if (strcmp(cmd, "evt") == 0)
    {
        g_cb_cmd_cnt++;
        return 1U;
    }
    return 0U;
}

static void stub_on_stats(void *ctx, uint8_t reset)
{
    (void)ctx;
    g_cb_stats_cnt++;
    g_cb_stats_reset = reset;
}

void test_cli_stats_command_and_rx_count(void)
{
    fake_uart_t fuart;
    uart_io_t io;
    Recorder r;
    Cli cli;
    CliCallbacks cb = {NULL, NULL, NULL, stub_on_stats, stub_on_command, NULL};

    g_cb_stats_cnt = 0U;
    g_cb_stats_reset = 0xFFU;
    rec_init(&r);

    /* "stats" -> reset=0, потім "stats reset" -> reset=1 */
    fake_uart_reset(&fuart, &io, "stats\r");
    cli_init(&cli, &io, &cb);
    TEST_ASSERT_EQUAL_UINT32(6U, cli_poll(&cli, &r, 0U, 0, 0, 16384, 1000U));
    TEST_ASSERT_EQUAL_UINT32(1U, g_cb_stats_cnt);
    TEST_ASSERT_EQUAL_UINT8(0U, g_cb_stats_reset);

    fake_uart_reset(&fuart, &io, "stats reset\r");
    TEST_ASSERT_EQUAL_UINT32(12U, cli_poll(&cli, &r, 0U, 0, 0, 16384, 1000U));
    TEST_ASSERT_EQUAL_UINT32(2U, g_cb_stats_cnt);
    TEST_ASSERT_EQUAL_UINT8(1U, g_cb_stats_reset);

    g_cb_cmd_cnt = 0U;
    fake_uart_reset(&fuart, &io, "evt\rfoo\r");
    (void)cli_poll(&cli, &r, 0U, 0, 0, 16384, 1000U);
    TEST_ASSERT_EQUAL_UINT32(1U, g_cb_cmd_cnt);
    TEST_ASSERT_NOT_NULL(strstr(fuart.tx_buf, "Unknown command"));

    /* Немає вхідних байтів — задача лише перевірила і нічого не зробила */
    fake_uart_reset(&fuart, &io, "");
    TEST_ASSERT_EQUAL_UINT32(0U, cli_poll(&cli, &r, 0U, 0, 0, 16384, 1000U));
}