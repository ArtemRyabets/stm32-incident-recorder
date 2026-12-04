#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

void test_mpu6050_init_verifies_exact_bus_sequence(void);
void test_mpu6050_handles_nack_timeout_and_wrong_id(void);
void test_mpu6050_raw_parsing_and_mg_conversion(void);
void test_ssd1306_init_probe_and_line_cache(void);
void test_ldr_conversions_and_error_paths(void);

void test_recorder_fsm_triggers_and_debounce(void);
void test_recorder_ring_buffer_wrap_and_clear(void);
void test_selftest_pass_fail_and_diag_nack(void);
void test_cli_commands_callbacks_and_validation(void);
void test_cli_stats_command_and_rx_count(void);

void test_perf_stat_min_avg_max_and_format(void);
void test_perf_period_jitter_missed_and_wraparound(void);
void test_perf_load_window_percent(void);
void test_evt_log_dump_format_and_order(void);
void test_evt_log_ring_overwrites_oldest(void);

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_mpu6050_init_verifies_exact_bus_sequence);
    RUN_TEST(test_mpu6050_handles_nack_timeout_and_wrong_id);
    RUN_TEST(test_mpu6050_raw_parsing_and_mg_conversion);
    RUN_TEST(test_ssd1306_init_probe_and_line_cache);
    RUN_TEST(test_ldr_conversions_and_error_paths);

    RUN_TEST(test_recorder_fsm_triggers_and_debounce);
    RUN_TEST(test_recorder_ring_buffer_wrap_and_clear);
    RUN_TEST(test_selftest_pass_fail_and_diag_nack);
    RUN_TEST(test_cli_commands_callbacks_and_validation);
    RUN_TEST(test_cli_stats_command_and_rx_count);

    RUN_TEST(test_perf_stat_min_avg_max_and_format);
    RUN_TEST(test_perf_period_jitter_missed_and_wraparound);
    RUN_TEST(test_perf_load_window_percent);
    RUN_TEST(test_evt_log_dump_format_and_order);
    RUN_TEST(test_evt_log_ring_overwrites_oldest);

    return UNITY_END();
}