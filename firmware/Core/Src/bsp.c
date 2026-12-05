#include "bsp.h"
#include "board_pins.h"
#include "platform_i2c.h"
#include "platform_io.h"
#include "platform_perf.h"
#include "platform_mem.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#ifdef APP_MUTEX_BUS
#include "semphr.h"
#endif
#include <stdio.h>
#include <string.h>

#ifndef FW_GIT_HASH
#define FW_GIT_HASH "unknown"
#endif

#define TRACE_SIZE 64U
#define MAX_TASKS  7U /* Bus, Controller, Sensor, Console, Hog, Display, IDLE */

static i2c_bus_t g_i2c_raw;
static adc_if_t  g_adc;
static uart_io_t g_uart;
static I2C_HandleTypeDef *g_hi2c = NULL;

/* Queue fill tracking (LR5 §8.4) */
static QActive *l_ao[QF_MAX_ACTIVE + 1U];
static uint8_t  l_qLen[QF_MAX_ACTIVE + 1U];
static uint8_t  l_qMax[QF_MAX_ACTIVE + 1U];
static uint8_t  l_deferMin = 0U;

/* Counters & metadata */
static uint32_t g_period_ms = 200U;
static uint8_t  g_fault_mpu = 0U;
static uint8_t  g_fault_bus = 0U;
static uint8_t  g_load_oled = 0U;
static uint32_t g_hog_ms    = 0U;

static uint32_t g_stats_reset_ms = 0U;
static uint32_t g_uart_rx_base   = 0U;
static uint32_t g_uart_ore_base  = 0U;
static volatile uint32_t g_mpu_err = 0U;
static volatile uint32_t g_bus_err = 0U;
static volatile uint32_t g_lost_lines = 0U;
static volatile uint32_t g_lost_btn   = 0U;
static volatile uint32_t g_lost_snap  = 0U; /* знімки OLED, відкинуті через повну чергу Display */
static volatile uint32_t g_unexp_ign  = 0U;
static uint32_t g_btn_accepted  = 0U;
static uint32_t g_btn_debounced = 0U;
static uint32_t g_os_tick_n     = 0U;

/* Stats (identical names to LR3/LR4 + bus_rt) */
static perf_stat_t g_st_cli, g_st_sensors, g_st_rec, g_st_msg, g_st_leds, g_st_oled;
static perf_stat_t g_st_tick, g_st_loop, g_st_overhead;
static perf_stat_t g_st_btn_accept, g_st_btn_led, g_st_isr_task;
static perf_stat_t g_st_i2c_wait, g_st_bus_rt, g_st_ctxsw, g_st_os_tick;
static perf_period_t g_per_tick;
static perf_load_t   g_load;
static uint32_t g_load_prev_t, g_load_prev_idle;
static evt_log_t g_evt;

/* Run-time stats base */
static TaskHandle_t g_rt_task[MAX_TASKS];
static uint8_t      g_rt_prio[MAX_TASKS];
static uint32_t     g_rt_base[MAX_TASKS];
static uint32_t     g_rt_total_base;

/* Trace buffer */
typedef struct { uint32_t t_us; const char *name; } trace_rec_t;
static trace_rec_t g_trace[TRACE_SIZE];
static volatile uint32_t g_trace_n = 0U;
static volatile uint8_t  g_trace_on = 0U;

/* ISR line accumulator for USART2 RX */
static char    s_rx_line[LINE_EVT_MAX];
static uint8_t s_rx_len = 0U;

/* Static IDLE task memory (required by configSUPPORT_STATIC_ALLOCATION=1) */
static StaticTask_t l_idleTcb;
static StackType_t  l_idleStk[configMINIMAL_STACK_SIZE];

#ifdef APP_MUTEX_BUS
static StaticSemaphore_t l_i2cMtxBuf;
static SemaphoreHandle_t l_i2cMtx = NULL;
#endif

void vApplicationGetIdleTaskMemory(StaticTask_t **ppxIdleTaskTCBBuffer,
                                   StackType_t **ppxIdleTaskStackBuffer,
                                   uint32_t *pulIdleTaskStackSize) {
    *ppxIdleTaskTCBBuffer   = &l_idleTcb;
    *ppxIdleTaskStackBuffer = l_idleStk;
    *pulIdleTaskStackSize   = configMINIMAL_STACK_SIZE;
}

static void panic_u32(uint32_t v) {
    char b[12];
    int i = 0;
    if (v == 0U) { platform_uart_panic_str("0"); return; }
    while (v > 0U && i < 11) { b[i++] = (char)('0' + (v % 10U)); v /= 10U; }
    while (i > 0) { char c[2] = { b[--i], '\0' }; platform_uart_panic_str(c); }
}

Q_NORETURN Q_onError(char const * const module, int_t const id) {
    taskDISABLE_INTERRUPTS();
    platform_uart_panic_str("\r\nQ_onError module=");
    platform_uart_panic_str((module != NULL) ? module : "?");
    platform_uart_panic_str(" id=");
    panic_u32((uint32_t)id);
    platform_uart_panic_str("\r\n");
    for (;;) {}
}

void vApplicationStackOverflowHook(TaskHandle_t t, char *name) {
    (void)t;
    taskDISABLE_INTERRUPTS();
    platform_uart_panic_str("\r\nFATAL stack overflow in ");
    platform_uart_panic_str(name);
    platform_uart_panic_str("\r\n");
    for (;;) {}
}

void vApplicationTickHook(void) {
    BaseType_t woken = pdFALSE;
    QTIMEEVT_TICK_FROM_ISR(0U, &woken, (void *)0);
    portYIELD_FROM_ISR(woken);
}

void QF_onStartup(void) {
    platform_uart_irq_enable();
    platform_btn_irq_init();
}

void QF_onCleanup(void) {}

void app_trace_switch_in(void) {
    if (g_trace_on != 0U && g_trace_n < TRACE_SIZE) {
        g_trace[g_trace_n].t_us = platform_perf_rt_counter();
        g_trace[g_trace_n].name = pcTaskGetName(NULL);
        g_trace_n++;
    }
}

void bsp_trace_queue_rx(const void *q, unsigned long waiting) {
    for (uint8_t p = 1U; p <= QF_MAX_ACTIVE; p++) {
        if (l_ao[p] != NULL && (const void *)l_ao[p]->eQueue == q) {
            if ((uint8_t)waiting > l_qMax[p]) {
                l_qMax[p] = (uint8_t)waiting;
            }
            break;
        }
    }
}

void app_os_tick_isr(void) {
    if ((++g_os_tick_n & 63U) == 0U) {
        uint32_t t0 = platform_perf_rt_counter();
        xPortSysTickHandler();
        uint32_t t1 = platform_perf_rt_counter();
        perf_stat_add(&g_st_os_tick, t1 - t0);
    } else {
        xPortSysTickHandler();
    }
}

/* EXTI ISR hook -> posts BTN_PRESS_SIG to AO_Controller */
void platform_btn_on_press(uint32_t t_press_us) {
    BaseType_t woken = pdFALSE;
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) { return; }
    SmallEvt *ev;
    Q_NEW_X_FROM_ISR(ev, SmallEvt, 0U, BTN_PRESS_SIG);
    if (ev == NULL) {
        g_lost_btn++;
        return;
    }
    ev->u0 = t_press_us;
#ifdef APP_POST_ASSERT
    QACTIVE_POST_FROM_ISR(AO_Controller, &ev->super, &woken, (void *)0);
#else
    if (!QACTIVE_POST_X_FROM_ISR(AO_Controller, &ev->super, 0U, &woken, (void *)0)) {
        g_lost_btn++;
    }
#endif
    portYIELD_FROM_ISR(woken);
}

/* USART2 RX ISR hook -> assembles command line and posts CMD_LINE_SIG to AO_Console */
void platform_uart_on_rx_byte(uint8_t ch) {
    BaseType_t woken = pdFALSE;
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) { return; }

    if (ch == '\r' || ch == '\n') {
        if (s_rx_len > 0U) {
            s_rx_line[s_rx_len] = '\0';
            LineEvt *ev;
#ifdef APP_POST_ASSERT
            ev = Q_NEW_FROM_ISR(LineEvt, CMD_LINE_SIG);
            memcpy(ev->text, s_rx_line, (size_t)s_rx_len + 1U);
            QACTIVE_POST_FROM_ISR(AO_Console, &ev->super, &woken, (void *)0);
#else
            Q_NEW_X_FROM_ISR(ev, LineEvt, 0U, CMD_LINE_SIG);
            if (ev != NULL) {
                memcpy(ev->text, s_rx_line, (size_t)s_rx_len + 1U);
                if (!QACTIVE_POST_X_FROM_ISR(AO_Console, &ev->super, 0U, &woken, (void *)0)) {
                    g_lost_lines++;
                }
            } else {
                g_lost_lines++;
            }
#endif
            s_rx_len = 0U;
            portYIELD_FROM_ISR(woken);
        }
    } else if (ch == '\b' || ch == 0x7FU) {
        if (s_rx_len > 0U) { s_rx_len--; }
    } else if (ch >= 0x20U && ch <= 0x7EU) {
        if (s_rx_len < (LINE_EVT_MAX - 1U)) {
            s_rx_line[s_rx_len++] = (char)ch;
        }
    }
}

void bsp_hw_bind(I2C_HandleTypeDef *hi2c, ADC_HandleTypeDef *hadc, UART_HandleTypeDef *huart) {
    g_hi2c = hi2c;
    platform_i2c_bind(&g_i2c_raw, hi2c);
    platform_adc_bind(&g_adc, hadc);
    platform_uart_bind(&g_uart, huart);
    evt_log_init(&g_evt);
    perf_stat_init(&g_st_os_tick, "os_tick");
    perf_stat_init(&g_st_ctxsw, "ctx_switch");
#ifdef APP_MUTEX_BUS
    l_i2cMtx = xSemaphoreCreateMutexStatic(&l_i2cMtxBuf);
#endif
}

void bsp_register_ao(QActive * const ao, uint8_t q_len) {
    if (ao->prio <= QF_MAX_ACTIVE) {
        l_ao[ao->prio] = ao;
        l_qLen[ao->prio] = q_len;
        l_qMax[ao->prio] = 0U;
    }
}

bus_status_t bsp_i2c_xfer(uint8_t op, uint8_t addr7, uint8_t reg,
                          const uint8_t *tx, uint8_t *rx, uint8_t len) {
    if (op == BUS_OP_WRITE)    { return g_i2c_raw.write(g_i2c_raw.ctx, addr7, tx, len); }
    if (op == BUS_OP_MEM_READ) { return g_i2c_raw.mem_read(g_i2c_raw.ctx, addr7, reg, rx, len); }
    return g_i2c_raw.probe(g_i2c_raw.ctx, addr7);
}

void bsp_i2c_recover(void) {
    if (g_hi2c != NULL) {
        CLEAR_BIT(g_hi2c->Instance->CR1, I2C_CR1_PE);
        for (volatile int i = 0; i < 40; i++) { __NOP(); }
        SET_BIT(g_hi2c->Instance->CR1, I2C_CR1_PE);
    }
}

bus_status_t bsp_adc_read(uint16_t *out_raw) { return g_adc.read_raw(g_adc.ctx, out_raw); }
void bsp_uart_write(const char *s) { g_uart.write_str(g_uart.ctx, s); }
void bsp_leds_set(uint8_t a, uint8_t b) { platform_leds_set(a, b); }
void bsp_btn_irq_clear(void) { platform_btn_irq_clear(); }
void bsp_probe_tick_on(void) { platform_probe_tick_on(); }
void bsp_probe_tick_off(void) { platform_probe_tick_off(); }
uint32_t bsp_tick_ms(void) { return platform_tick_ms(); }
uint32_t bsp_now_us(void) { return platform_perf_now_us(); }
const char *bsp_fw_hash(void) { return FW_GIT_HASH; }

void bsp_evt_add(evt_id_t id, uint32_t t_us) {
    taskENTER_CRITICAL();
    evt_log_add(&g_evt, id, t_us);
    taskEXIT_CRITICAL();
}
void bsp_evt_clear(void) {
    taskENTER_CRITICAL();
    evt_log_init(&g_evt);
    taskEXIT_CRITICAL();
}
void bsp_evt_dump(void) { evt_log_dump(&g_evt, &g_uart, FW_GIT_HASH); }

static void rt_snapshot(void) {
    QActive * const aos[6] = { AO_Bus, AO_Controller, AO_Sensor, AO_Console, AO_Hog, AO_Display };
    for (uint32_t i = 0U; i < 6U; i++) {
        g_rt_task[i] = aos[i]->thread;
        g_rt_prio[i] = aos[i]->prio;
        g_rt_base[i] = (g_rt_task[i] != NULL) ? ulTaskGetRunTimeCounter(g_rt_task[i]) : 0U;
    }
    g_rt_task[6] = xTaskGetIdleTaskHandle();
    g_rt_prio[6] = 0U;
    g_rt_base[6] = (g_rt_task[6] != NULL) ? ulTaskGetRunTimeCounter(g_rt_task[6]) : 0U;
    g_rt_total_base = platform_perf_rt_counter();
}

void bsp_perf_reset(void) {
    perf_stat_init(&g_st_cli, "cli");
    perf_stat_init(&g_st_sensors, "sensors");
    perf_stat_init(&g_st_rec, "rec");
    perf_stat_init(&g_st_msg, "msg");
    perf_stat_init(&g_st_leds, "leds");
    perf_stat_init(&g_st_oled, "oled");
    perf_stat_init(&g_st_tick, "tick");
    perf_stat_init(&g_st_loop, "loop");
    perf_stat_init(&g_st_overhead, "perf_overhead");
    perf_stat_init(&g_st_btn_accept, "btn_accept");
    perf_stat_init(&g_st_btn_led, "btn_led");
    perf_stat_init(&g_st_isr_task, "isr_to_task");
    perf_stat_init(&g_st_i2c_wait, "i2c_wait");
    perf_stat_init(&g_st_bus_rt, "bus_rt");
    perf_stat_init(&g_st_ctxsw, "ctx_switch");
    perf_stat_init(&g_st_os_tick, "os_tick");
    perf_period_init(&g_per_tick, "tick", g_period_ms * 1000U);
    g_btn_accepted = 0U; g_btn_debounced = 0U;
    g_mpu_err = 0U; g_bus_err = 0U;
    g_lost_lines = 0U; g_lost_btn = 0U; g_lost_snap = 0U; g_unexp_ign = 0U;
    for (uint8_t p = 1U; p <= QF_MAX_ACTIVE; p++) { l_qMax[p] = 0U; }
    g_stats_reset_ms = platform_tick_ms();
    g_uart_rx_base = platform_uart_rx_bytes();
    g_uart_ore_base = platform_uart_ore_count();
    g_load_prev_t = platform_perf_now_us();
    g_load_prev_idle = ulTaskGetIdleRunTimeCounter();
    perf_load_init(&g_load, 1000000U, g_load_prev_t);
    rt_snapshot();
    for (uint32_t i = 0U; i < 100U; i++) {
        uint32_t a = platform_perf_now_us();
        uint32_t b = platform_perf_now_us();
        perf_stat_add(&g_st_overhead, b - a);
    }
}

void bsp_load_update(void) {
    uint32_t idle = ulTaskGetIdleRunTimeCounter();
    uint32_t now  = platform_perf_now_us();
    uint32_t dt   = now - g_load_prev_t;
    uint32_t di   = idle - g_load_prev_idle;
    perf_load_add_busy(&g_load, (dt > di) ? (dt - di) : 0U);
    (void)perf_load_update(&g_load, now);
    g_load_prev_t = now;
    g_load_prev_idle = idle;
}

void bsp_print_stats(void) {
    char line[112];
    snprintf(line, sizeof(line), "RUN fw=%s t_ms=%lu since_reset_ms=%lu period_ms=%lu fault_mpu=%u load_oled=%u\r\n",
             FW_GIT_HASH, (unsigned long)platform_tick_ms(),
             (unsigned long)(platform_tick_ms() - g_stats_reset_ms),
             (unsigned long)g_period_ms, (unsigned)g_fault_mpu, (unsigned)g_load_oled);
    bsp_uart_write(line);

    const perf_stat_t *st[] = {
        &g_st_cli, &g_st_sensors, &g_st_rec, &g_st_msg, &g_st_leds,
        &g_st_oled, &g_st_tick, &g_st_loop, &g_st_overhead,
        &g_st_btn_accept, &g_st_btn_led, &g_st_isr_task,
        &g_st_i2c_wait, &g_st_bus_rt, &g_st_ctxsw, &g_st_os_tick
    };
    for (uint32_t i = 0U; i < (sizeof(st) / sizeof(st[0])); i++) {
        (void)perf_stat_format(st[i], line, sizeof(line));
        bsp_uart_write(line);
    }
    (void)perf_period_format(&g_per_tick, line, sizeof(line));
    bsp_uart_write(line);
    snprintf(line, sizeof(line), "JITAT name=tick min_at_us=%lu max_at_us=%lu\r\n",
             (unsigned long)g_per_tick.jit_min_at_us, (unsigned long)g_per_tick.jit_max_at_us);
    bsp_uart_write(line);
    (void)perf_load_format(&g_load, line, sizeof(line));
    bsp_uart_write(line);
#ifndef APP_DIAG /* діагностична збірка: звільнити Flash під рядок DIAG */
    snprintf(line, sizeof(line), "PERF source=systick reads=%lu glitches=%lu glitch_max_us=%lu glitch_isr=%lu\r\n",
             (unsigned long)platform_perf_reads(), (unsigned long)platform_perf_glitches(),
             (unsigned long)platform_perf_glitch_max_us(), (unsigned long)platform_perf_glitch_isr());
    bsp_uart_write(line);
    /* Ті самі рядки, що в ЛР3-ЛР4: фаза тіку і захисна зона. Детальні рядки GLITCH
     * не виводяться: з ними прошивка не вміщується у 32 КБ Flash; кількість і
     * максимальний відскок збоїв уже є в рядку PERF. */
    uint32_t pn = 0U;
    int32_t pmin = 0;
    int32_t pmax = 0;
    platform_perf_tick_phase(&pn, &pmin, &pmax);
    snprintf(line, sizeof(line), "TICKPHASE n=%lu min_us=%ld max_us=%ld\r\n",
             (unsigned long)pn, (long)pmin, (long)pmax);
    bsp_uart_write(line);
    snprintf(line, sizeof(line), "GUARD zone_us=50 hits=%lu\r\n",
             (unsigned long)platform_perf_guard_hits());
    bsp_uart_write(line);
    snprintf(line, sizeof(line), "UART rx_bytes=%lu ore=%lu\r\n",
             (unsigned long)(platform_uart_rx_bytes() - g_uart_rx_base),
             (unsigned long)(platform_uart_ore_count() - g_uart_ore_base));
    bsp_uart_write(line);
    snprintf(line, sizeof(line), "I2C mpu_err=%lu bus_err=%lu\r\n",
             (unsigned long)g_mpu_err, (unsigned long)g_bus_err);
    bsp_uart_write(line);
    snprintf(line, sizeof(line), "BTN edges=%lu accepted=%lu missed=%lu\r\n",
             (unsigned long)platform_btn_irq_edges(), (unsigned long)g_btn_accepted, (unsigned long)g_lost_btn);
    bsp_uart_write(line);
    snprintf(line, sizeof(line), "QP tick_hz=%lu hog_ms=%lu btn_deb=%lu fault_bus=%u unexp=%lu lost_lines=%lu\r\n",
             (unsigned long)configTICK_RATE_HZ, (unsigned long)g_hog_ms,
             (unsigned long)g_btn_debounced, (unsigned)g_fault_bus,
             (unsigned long)g_unexp_ign, (unsigned long)g_lost_lines);
    bsp_uart_write(line);
#endif
}

void bsp_print_mem(void) {
    char line[96];
    snprintf(line, sizeof(line), "MEM stack_used=%lu stack_reserved=%lu heap_used=%lu heap_reserved=%lu\r\n",
             (unsigned long)platform_stack_used_bytes(), (unsigned long)platform_stack_reserved_bytes(),
             (unsigned long)platform_heap_used_bytes(), (unsigned long)platform_heap_reserved_bytes());
    bsp_uart_write(line);
}

void bsp_print_tasks(void) {
    uint32_t dt_total = platform_perf_rt_counter() - g_rt_total_base;
    char line[112];
    for (uint32_t i = 0U; i < MAX_TASKS; i++) {
        TaskHandle_t h = g_rt_task[i];
        if (h == NULL) { continue; }
        uint32_t run = ulTaskGetRunTimeCounter(h) - g_rt_base[i];
        uint32_t pct10 = (dt_total > 0U) ? (uint32_t)(((uint64_t)run * 1000U) / dt_total) : 0U;
        snprintf(line, sizeof(line), "TASK name=%s prio=%u run_us=%lu cpu_pct=%lu.%lu stack_free_min_words=%u\r\n",
                 pcTaskGetName(h), (unsigned)g_rt_prio[i], (unsigned long)run,
                 (unsigned long)(pct10 / 10U), (unsigned long)(pct10 % 10U),
                 (unsigned)uxTaskGetStackHighWaterMark(h));
        bsp_uart_write(line);
    }
    snprintf(line, sizeof(line), "TASKS window_us=%lu\r\n", (unsigned long)dt_total);
    bsp_uart_write(line);
}

void bsp_print_heap(void) {
    bsp_uart_write("HEAP free=0 min_ever_free=0 total=0 (static QP/C)\r\n");
}

void bsp_print_qstat(void) {
    char line[80];
    for (uint8_t p = QF_MAX_ACTIVE; p >= 1U; p--) {
        if (l_ao[p] != NULL) {
            snprintf(line, sizeof(line), "QUEUE %s max_used=%u/%u\r\n",
                     pcTaskGetName(l_ao[p]->thread), (unsigned)l_qMax[p], (unsigned)l_qLen[p]);
            bsp_uart_write(line);
        }
    }
    /* QEQueue має qLen + 1 місце (frontEvt), тобто 6 + 1 = 7 */
    snprintf(line, sizeof(line), "DEFER Console min_free=%u/7\r\n", (unsigned)l_deferMin);
    bsp_uart_write(line);
    for (uint_fast8_t k = 1U; k <= 3U; k++) {
        snprintf(line, sizeof(line), "POOL %u min_free=%u free=%u use=%u\r\n",
                 (unsigned)k, (unsigned)QF_getPoolMin(k),
                 (unsigned)QF_getPoolFree(k), (unsigned)QF_getPoolUse(k));
        bsp_uart_write(line);
    }
    snprintf(line, sizeof(line), "LOST lines=%lu btn=%lu snap=%lu\r\n",
             (unsigned long)g_lost_lines, (unsigned long)g_lost_btn, (unsigned long)g_lost_snap);
    bsp_uart_write(line);
#ifdef APP_DIAG
    snprintf(line, sizeof(line), "DIAG disp_post=%lu bus_disp=%lu disp_done=%lu disp_idle=%lu disp_snap=%lu\r\n",
             (unsigned long)g_dg_disp_post, (unsigned long)g_dg_bus_disp, (unsigned long)g_dg_disp_done,
             (unsigned long)g_dg_disp_idle, (unsigned long)g_dg_disp_snap);
    bsp_uart_write(line);
#endif
}

void bsp_trace_ctrl(uint8_t on) {
    if (on != 0U) { g_trace_n = 0U; g_trace_on = 1U; }
    else { g_trace_on = 0U; }
}

void bsp_trace_dump(void) {
    char line[64];
    uint32_t n = g_trace_n;
    for (uint32_t i = 0U; i < n; i++) {
        snprintf(line, sizeof(line), "TRACE i=%lu t_us=%lu task=%s\r\n",
                 (unsigned long)i, (unsigned long)g_trace[i].t_us, g_trace[i].name);
        bsp_uart_write(line);
    }
}

void bsp_set_period_meta(uint32_t ms) {
    g_period_ms = ms;
    perf_period_init(&g_per_tick, "tick", ms * 1000U);
}
void bsp_set_fault_mpu_meta(uint8_t on) { g_fault_mpu = on; }
void bsp_set_fault_bus_meta(uint8_t on) { g_fault_bus = on; }
void bsp_set_load_oled_meta(uint8_t on) { g_load_oled = on; }
void bsp_set_hog_meta(uint32_t ms) { g_hog_ms = ms; }
uint32_t bsp_get_period_ms(void) { return g_period_ms; }
uint8_t bsp_get_load_oled(void) { return g_load_oled; }

void bsp_stat_cli(uint32_t d) { perf_stat_add(&g_st_cli, d); }
void bsp_stat_sensors(uint32_t d) { perf_stat_add(&g_st_sensors, d); }
void bsp_stat_rec(uint32_t d) { perf_stat_add(&g_st_rec, d); }
void bsp_stat_msg(uint32_t d) { perf_stat_add(&g_st_msg, d); }
void bsp_stat_leds(uint32_t d) { perf_stat_add(&g_st_leds, d); }
void bsp_stat_oled(uint32_t d) { perf_stat_add(&g_st_oled, d); }
void bsp_stat_tick(uint32_t d) { perf_stat_add(&g_st_tick, d); }
void bsp_stat_btn(uint32_t isr_us, uint32_t acc_us, uint32_t led_us, uint8_t accepted) {
    perf_stat_add(&g_st_isr_task, isr_us);
    if (accepted != 0U) {
        perf_stat_add(&g_st_btn_accept, acc_us);
        perf_stat_add(&g_st_btn_led, led_us);
        g_btn_accepted++;
    } else {
        g_btn_debounced++;
    }
}
void bsp_stat_i2c_wait(uint32_t wait_us, uint32_t rt_us) {
    perf_stat_add(&g_st_i2c_wait, wait_us);
    perf_stat_add(&g_st_bus_rt, rt_us);
}
void bsp_period_mark(uint32_t now_us) { perf_period_mark(&g_per_tick, now_us); }
void bsp_inc_mpu_err(void) { g_mpu_err++; }
void bsp_inc_bus_err(void) { g_bus_err++; }
void bsp_inc_lost_snap(void) { g_lost_snap++; }
void bsp_inc_unexp_ignored(void) { g_unexp_ign++; }
void bsp_set_defer_min(uint8_t m) { l_deferMin = m; }

void bsp_spin_ms(uint32_t ms) {
    TickType_t t0 = xTaskGetTickCount();
    TickType_t ticks = pdMS_TO_TICKS(ms);
    if (ticks == 0U && ms > 0U) { ticks = 1U; }
    while ((xTaskGetTickCount() - t0) < ticks) {}
}

void bsp_delay_ms_mutant(uint32_t ms) {
#ifdef APP_BLOCK_HANDLER
    vTaskDelay(pdMS_TO_TICKS(ms));
#else
    (void)ms;
#endif
}

void bsp_mutex_i2c_lock(uint8_t is_sensor) {
#ifdef APP_MUTEX_BUS
    uint32_t t0 = (is_sensor != 0U) ? platform_perf_now_us() : 0U;
    (void)xSemaphoreTake(l_i2cMtx, portMAX_DELAY);
    if (is_sensor != 0U) {
        perf_stat_add(&g_st_i2c_wait, platform_perf_now_us() - t0);
    }
#else
    (void)is_sensor;
#endif
}

void bsp_mutex_i2c_unlock(void) {
#ifdef APP_MUTEX_BUS
    (void)xSemaphoreGive(l_i2cMtx);
#endif
}

void bsp_ctxsw_bench(void) {
    /* Measure round-trip post to higher-prio AO_Bus (probe 0x3C) or report stats */
    char line[80];
    (void)perf_stat_format(&g_st_ctxsw, line, sizeof(line));
    bsp_uart_write(line);
}