#ifndef APP_AO_H_
#define APP_AO_H_

#include "qpc.h"
#include "bus_if.h"
#include "mpu6050.h"
#include "ssd1306.h"
#include "ldr.h"
#include "recorder.h"
#include "perf_stats.h"
#include "evt_log.h"
#include <stdint.h>

#ifndef APP_TICK_RATE_HZ
#define APP_TICK_RATE_HZ 1000U
#endif

#define BSP_TICKS_PER_SEC ((uint32_t)APP_TICK_RATE_HZ)
#define MS_TO_TICKS(ms_)  ((QTimeEvtCtr)((((uint32_t)(ms_) * BSP_TICKS_PER_SEC) + 999U) / 1000U))

/* Bus як власник шини стоїть вище за всіх своїх клієнтів (Sensor, Console,
 * Display), п. 5.8. Controller не є клієнтом Bus, тому стоїть вище за стелю
 * шини: обмін на шині не затримує реакцію на кнопку (трасування ЛР5:
 * при Bus = 6 кнопка чекала кінця обміну OLED до 11 мс). */
#define AO_PRIO_CONTROLLER 6U
#define AO_PRIO_BUS        5U
#define AO_PRIO_SENSOR     4U
#define AO_PRIO_CONSOLE    3U
#define AO_PRIO_HOG        2U
#define AO_PRIO_DISPLAY    1U

/* Запис у Wokwi коштує ~0,65 мс на байт (затримка драйвера ЛР2). Блок
 * 16 байт займав Bus на 11,2 мс, і тік Sensor чекав його кінця (±11 мс).
 * Блок 4 байти (5 з керуючим) обмежує один обмін ~3,3 мс. Відома проблема:
 * якщо кадр OLED довший за період Sensor, ланцюжок Display <-> Bus іноді
 * сповільнюється до одного обміну на тік (журнал проблем ЛР5). */
#define OLED_CHUNK_BYTES   4U
#define LINE_EVT_MAX       72U  /* найдовший рядок ЛР3-ЛР4: [ALERT ...] і рядок журналу, 62-66 символів */
#define BUS_REQ_DATA_MAX   8U   /* найбільший запис: команда вікна OLED, 7 байт */

enum AppSignals {
    /* Published signals (< MAX_PUB_SIG) */
    SAMPLE_READY_SIG = Q_USER_SIG,
    ALARM_SIG,
    MAX_PUB_SIG,

    /* Direct signals */
    BTN_PRESS_SIG = MAX_PUB_SIG,
    SENSOR_TICK_SIG,
    SENSOR_RETRY_SIG,
    SENSOR_SET_PERIOD_SIG,
    SENSOR_SET_FAULT_SIG,

    BUS_REQ_SIG,
    BUS_DONE_SIG,
    BUS_RECOVER_SIG,
    BUS_SET_FAULT_SIG,

    OLED_SNAP_SIG,
    OLED_SET_LOAD_SIG,

    CMD_LINE_SIG,
    CMD_REC_SIG,
    PRINT_LINE_SIG,
    PRINT_CONST_SIG,
    CONSOLE_START_SIG,

    HOG_SET_SIG,
    HOG_STEP_SIG,
    HOG_WAKE_SIG,

    MAX_SIG
};

enum BusOp {
    BUS_OP_WRITE = 0U,
    BUS_OP_MEM_READ = 1U,
    BUS_OP_PROBE = 2U
};

enum RecCmdCode {
    REC_CMD_STATUS = 0U,
    REC_CMD_ARM,
    REC_CMD_DISARM,
    REC_CMD_ACK,
    REC_CMD_LOG,
    REC_CMD_CLEAR,
    REC_CMD_SET_SHOCK,
    REC_CMD_SET_LIGHT
};

/* Pool 1 (small): <= 24 B payload */
typedef struct {
    QEvt super;
    uint32_t u0;
    uint32_t u1;
    int16_t  ax;
    int16_t  ay;
    int16_t  az;
    uint16_t u2;
    uint8_t  b0;
    uint8_t  b1;
    uint8_t  b2;
    uint8_t  b3;
} SmallEvt;

/* Pool 2 (medium): Bus request (~40 B) */
typedef struct {
    QEvt super;
    QActive *replyTo;
    uint32_t t0_us;
    uint8_t  op;
    uint8_t  addr7;
    uint8_t  reg;
    uint8_t  len;
    uint8_t  tag;
    uint8_t  data[BUS_REQ_DATA_MAX];
} BusReqEvt;

/* Pool 3 (large): Console text / command line (~60 B) */
typedef struct {
    QEvt super;
    char text[LINE_EVT_MAX];
} LineEvt;

/* Static size ordering check for QF_poolInit */
Q_ASSERT_STATIC(sizeof(SmallEvt) < sizeof(BusReqEvt));
Q_ASSERT_STATIC(sizeof(BusReqEvt) < sizeof(LineEvt));

/* Active Object opaque pointers */
extern QActive * const AO_Bus;
extern QActive * const AO_Controller;
extern QActive * const AO_Sensor;
extern QActive * const AO_Console;
extern QActive * const AO_Hog;
extern QActive * const AO_Display;

/* AO constructors */
void Bus_ctor(void);
void Controller_ctor(void);
void Sensor_ctor(void);
void Console_ctor(void);
void Hog_ctor(void);
void Display_ctor(void);

/* BSP services callable from AOs (no HAL/FreeRTOS types exposed) */
bus_status_t bsp_i2c_xfer(uint8_t op, uint8_t addr7, uint8_t reg,
                          const uint8_t *tx, uint8_t *rx, uint8_t len);
void bsp_i2c_recover(void);
bus_status_t bsp_adc_read(uint16_t *out_raw);
void bsp_uart_write(const char *s);
void bsp_leds_set(uint8_t arm_on, uint8_t alert_on);
void bsp_btn_irq_clear(void);
void bsp_probe_tick_on(void);
void bsp_probe_tick_off(void);
uint32_t bsp_tick_ms(void);
uint32_t bsp_now_us(void);

/* Measurement / diagnostic hooks in bsp.c */
void bsp_perf_reset(void);
void bsp_evt_add(evt_id_t id, uint32_t t_us);
void bsp_evt_clear(void);
void bsp_evt_dump(void);
void bsp_print_stats(void);
void bsp_print_mem(void);
void bsp_print_tasks(void);
void bsp_print_heap(void);
void bsp_print_qstat(void);
void bsp_trace_ctrl(uint8_t on);
void bsp_trace_dump(void);
void bsp_load_update(void);
void bsp_set_period_meta(uint32_t ms);
void bsp_set_fault_mpu_meta(uint8_t on);
void bsp_set_fault_bus_meta(uint8_t on);
void bsp_set_load_oled_meta(uint8_t on);
void bsp_set_hog_meta(uint32_t ms);
uint32_t bsp_get_period_ms(void);
uint8_t bsp_get_load_oled(void);
const char *bsp_fw_hash(void);

/* Stat recorders */
void bsp_stat_cli(uint32_t dt_us);
void bsp_stat_sensors(uint32_t dt_us);
void bsp_stat_rec(uint32_t dt_us);
void bsp_stat_msg(uint32_t dt_us);
void bsp_stat_leds(uint32_t dt_us);
void bsp_stat_oled(uint32_t dt_us);
void bsp_stat_tick(uint32_t dt_us);
void bsp_stat_btn(uint32_t isr_us, uint32_t accept_us, uint32_t led_us, uint8_t accepted);
void bsp_stat_i2c_wait(uint32_t wait_us, uint32_t rt_us);
void bsp_period_mark(uint32_t now_us);
void bsp_inc_mpu_err(void);
void bsp_inc_bus_err(void);
void bsp_inc_lost_snap(void);

/* ЛР5, тимчасова діагностика ланцюжка Display <-> Bus (збірка FW_DEFS=-DAPP_DIAG,
 * рядок DIAG у qstat). У звичайній збірці макрос DG_INC порожній. */
#ifdef APP_DIAG
extern volatile uint32_t g_dg_disp_done;  /* BUS_DONE, отримані Display у drawing */
extern volatile uint32_t g_dg_disp_idle;  /* BUS_DONE, отримані Display у idle (ігноровані) */
extern volatile uint32_t g_dg_disp_post;  /* BUS_REQ, надіслані Display */
extern volatile uint32_t g_dg_disp_snap;  /* OLED_SNAP, отримані у drawing */
extern volatile uint32_t g_dg_bus_disp;   /* запити Display, обслужені Bus */
#define DG_INC(v_) ((v_)++)
#else
#define DG_INC(v_) ((void)0)
#endif
void bsp_inc_unexp_ignored(void);
void bsp_set_defer_min(uint8_t min_free);
void bsp_spin_ms(uint32_t ms);
void bsp_delay_ms_mutant(uint32_t ms);
void bsp_mutex_i2c_lock(uint8_t is_sensor);
void bsp_mutex_i2c_unlock(void);
void bsp_ctxsw_bench(void);

/* Helper: post a short text line to AO_Console */
void console_post_line(QActive const *sender, const char *s);
void console_post_const(QActive const *sender, const char *lit);

#endif /* APP_AO_H_ */