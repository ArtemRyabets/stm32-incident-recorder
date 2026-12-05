#include "app_ao.h"
#include <stdio.h>
#include <string.h>

#define CONSOLE_DEFER_LEN 6U
#define ST_TAG_WHOAMI     1U
#define ST_TAG_ACCEL      2U
#define ST_TAG_OLED       3U
#define ST_TAG_DIAG_NACK  4U

typedef struct {
    QActive super;
    QEQueue deferQ;
    QEvtPtr deferSto[CONSOLE_DEFER_LEN];
    uint8_t isBoot;
    uint8_t mpuId;
    uint8_t mpuIdOk;
    uint8_t mpuOk;
    uint8_t oledOk;
} Console;

static Console l_con;
QActive * const AO_Console = &l_con.super;

static QState Con_initial(Console * const me, void const * const par);
static QState Con_common(Console * const me, QEvt const * const e);
static QState Con_waitBus(Console * const me, QEvt const * const e);
static QState Con_ready(Console * const me, QEvt const * const e);

void Console_ctor(void) {
    QActive_ctor(&l_con.super, Q_STATE_CAST(&Con_initial));
    QEQueue_init(&l_con.deferQ, l_con.deferSto, Q_DIM(l_con.deferSto));
    l_con.isBoot = 1U;
}

void console_post_line(QActive const *sender, const char *s) {
    (void)sender;
    LineEvt *ev = Q_NEW_X(LineEvt, 1U, PRINT_LINE_SIG);
    if (ev != (LineEvt *)0) {
        size_t n = strlen(s);
        if (n >= LINE_EVT_MAX) { n = LINE_EVT_MAX - 1U; }
        memcpy(ev->text, s, n);
        ev->text[n] = '\0';
        (void)QACTIVE_POST_X(AO_Console, &ev->super, 1U, sender);
    }
}

void console_post_const(QActive const *sender, const char *lit) {
    (void)sender;
    SmallEvt *ev = Q_NEW_X(SmallEvt, 1U, PRINT_CONST_SIG);
    if (ev != (SmallEvt *)0) {
        ev->u0 = (uint32_t)(uintptr_t)lit;
        (void)QACTIVE_POST_X(AO_Console, &ev->super, 1U, sender);
    }
}

static uint8_t parse_u32(const char *s, uint32_t *out) {
    if (s == (const char *)0 || *s < '0' || *s > '9') { return 0U; }
    uint32_t v = 0U;
    while (*s >= '0' && *s <= '9') {
        v = v * 10U + (uint32_t)(*s - '0');
        s++;
    }
    if (*s != '\0') { return 0U; }
    *out = v;
    return 1U;
}

static void con_start_selftest(Console * const me) {
    me->mpuId = 0U; me->mpuIdOk = 0U; me->mpuOk = 0U; me->oledOk = 0U;
    bsp_uart_write("[SELFTEST] BEGIN\r\n");
    BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
    req->replyTo = &me->super;
    req->t0_us   = bsp_now_us();
    req->op      = BUS_OP_MEM_READ;
    req->addr7   = MPU6050_I2C_ADDR_DEFAULT;
    req->reg     = MPU6050_REG_WHO_AM_I;
    req->len     = 1U;
    req->tag     = ST_TAG_WHOAMI;
    QACTIVE_POST(AO_Bus, &req->super, &me->super);
}

static void con_post_rec_cmd(Console * const me, uint8_t code, uint32_t arg) {
    (void)me;
    SmallEvt *ev = Q_NEW(SmallEvt, CMD_REC_SIG);
    ev->b0 = code;
    ev->u0 = arg;
    QACTIVE_POST(AO_Controller, &ev->super, &me->super);
}

static uint8_t con_exec(Console * const me, char *cmd) {
    char out[96];
    size_t len = strlen(cmd);
    while (len > 0U && cmd[len - 1U] == ' ') { cmd[--len] = '\0'; }
    if (len == 0U) { return 0U; }

    /* Echo full line so run_scenario.py confirms receipt without interleaving */
    bsp_uart_write(cmd);
    bsp_uart_write("\r\n");

    for (size_t i = 0U; i < len; i++) {
        if (cmd[i] >= 'A' && cmd[i] <= 'Z') {
            cmd[i] = (char)(cmd[i] + ('a' - 'A'));
        }
    }

    if (strcmp(cmd, "help") == 0) {
        bsp_uart_write("Cmds: status selftest diag nack arm disarm ack log clear\r\n"
                       "set shock|light|period <n>, fault mpu|bus on|off, load oled on|off\r\n"
                       "stats [reset], evt [clear], mem, tasks, heap, qstat, trace [on|off], os hog|ctxsw, qp unexp\r\n");
    } else if (strcmp(cmd, "status") == 0) {
        con_post_rec_cmd(me, REC_CMD_STATUS, 0U);
    } else if (strcmp(cmd, "arm") == 0) {
        con_post_rec_cmd(me, REC_CMD_ARM, 0U);
    } else if (strcmp(cmd, "disarm") == 0) {
        con_post_rec_cmd(me, REC_CMD_DISARM, 0U);
    } else if (strcmp(cmd, "ack") == 0) {
        con_post_rec_cmd(me, REC_CMD_ACK, 0U);
    } else if (strcmp(cmd, "log") == 0) {
        con_post_rec_cmd(me, REC_CMD_LOG, 0U);
    } else if (strcmp(cmd, "clear") == 0) {
        con_post_rec_cmd(me, REC_CMD_CLEAR, 0U);
    } else if (strncmp(cmd, "set shock ", 10U) == 0) {
        uint32_t v = 0U;
        if (parse_u32(&cmd[10], &v) && v >= 500U && v <= 50000U) {
            con_post_rec_cmd(me, REC_CMD_SET_SHOCK, v);
        } else { bsp_uart_write("ERR: expected 500..50000\r\n"); }
    } else if (strncmp(cmd, "set light ", 10U) == 0) {
        uint32_t v = 0U;
        if (parse_u32(&cmd[10], &v) && v >= 50U && v <= 4000U) {
            con_post_rec_cmd(me, REC_CMD_SET_LIGHT, v);
        } else { bsp_uart_write("ERR: expected 50..4000\r\n"); }
    } else if (strncmp(cmd, "set period ", 11U) == 0) {
        uint32_t v = 0U;
        if (parse_u32(&cmd[11], &v) && v >= 10U && v <= 2000U) {
            SmallEvt *ev = Q_NEW(SmallEvt, SENSOR_SET_PERIOD_SIG);
            ev->u0 = v;
            QACTIVE_POST(AO_Sensor, &ev->super, &me->super);
            snprintf(out, sizeof(out), "OK: period_ms=%lu\r\n", (unsigned long)v);
            bsp_uart_write(out);
        } else { bsp_uart_write("ERR: expected 10..2000\r\n"); }
    } else if (strcmp(cmd, "fault mpu on") == 0 || strcmp(cmd, "fault mpu off") == 0) {
        uint8_t on = (cmd[11] == 'n') ? 1U : 0U;
        SmallEvt *ev = Q_NEW(SmallEvt, SENSOR_SET_FAULT_SIG);
        ev->b0 = on;
        QACTIVE_POST(AO_Sensor, &ev->super, &me->super);
        bsp_uart_write(on ? "OK: fault mpu ON\r\n" : "OK: fault mpu OFF\r\n");
    } else if (strcmp(cmd, "fault bus on") == 0 || strcmp(cmd, "fault bus off") == 0) {
        uint8_t on = (cmd[11] == 'n') ? 1U : 0U;
        SmallEvt *ev = Q_NEW(SmallEvt, BUS_SET_FAULT_SIG);
        ev->b0 = on;
        QACTIVE_POST(AO_Bus, &ev->super, &me->super);
        bsp_uart_write(on ? "OK: fault bus ON\r\n" : "OK: fault bus OFF\r\n");
    } else if (strcmp(cmd, "load oled on") == 0 || strcmp(cmd, "load oled off") == 0) {
        uint8_t on = (cmd[11] == 'n') ? 1U : 0U;
        SmallEvt *ev = Q_NEW(SmallEvt, OLED_SET_LOAD_SIG);
        ev->b0 = on;
        QACTIVE_POST(AO_Display, &ev->super, &me->super);
        bsp_uart_write(on ? "OK: load oled ON\r\n" : "OK: load oled OFF\r\n");
    } else if (strcmp(cmd, "selftest") == 0) {
        me->isBoot = 0U;
        con_start_selftest(me);
        return 1U;
    } else if (strcmp(cmd, "diag nack") == 0) {
        me->isBoot = 0U;
        BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
        req->replyTo = &me->super;
        req->t0_us   = bsp_now_us();
        req->op      = BUS_OP_PROBE;
        req->addr7   = 0x69U;
        req->len     = 0U;
        req->tag     = ST_TAG_DIAG_NACK;
        QACTIVE_POST(AO_Bus, &req->super, &me->super);
        return 1U;
    } else if (strcmp(cmd, "stats reset") == 0) {
        bsp_perf_reset();
        bsp_uart_write("OK: stats reset\r\n");
    } else if (strcmp(cmd, "stats") == 0) {
        bsp_print_stats();
    } else if (strcmp(cmd, "evt") == 0) {
        bsp_evt_dump();
    } else if (strcmp(cmd, "evt clear") == 0) {
        bsp_evt_clear();
        bsp_uart_write("OK: event log cleared\r\n");
    } else if (strcmp(cmd, "mem") == 0) {
        bsp_print_mem();
    } else if (strcmp(cmd, "tasks") == 0) {
        bsp_print_tasks();
    } else if (strcmp(cmd, "heap") == 0) {
        bsp_print_heap();
    } else if (strcmp(cmd, "qstat") == 0) {
        bsp_set_defer_min((uint8_t)me->deferQ.nMin);
        bsp_print_qstat();
    } else if (strcmp(cmd, "trace on") == 0) {
        bsp_trace_ctrl(1U);
        bsp_uart_write("OK: trace on\r\n");
    } else if (strcmp(cmd, "trace off") == 0 || strcmp(cmd, "trace") == 0) {
        bsp_trace_ctrl(0U);
        bsp_trace_dump();
    } else if (strncmp(cmd, "os hog ", 7U) == 0) {
        uint32_t ms = 0U;
        if (parse_u32(&cmd[7], &ms)) {
            SmallEvt *ev = Q_NEW(SmallEvt, HOG_SET_SIG);
            ev->u0 = ms;
            QACTIVE_POST(AO_Hog, &ev->super, &me->super);
            snprintf(out, sizeof(out), "OK: hog_ms=%lu\r\n", (unsigned long)ms);
            bsp_uart_write(out);
        }
    } else if (strcmp(cmd, "os ctxsw") == 0) {
        bsp_ctxsw_bench();
    } else if (strcmp(cmd, "qp unexp") == 0) {
        /* Scenario 9.3.6: inject unexpected late BUS_DONE_SIG into AO_Sensor */
        SmallEvt *ev = Q_NEW(SmallEvt, BUS_DONE_SIG);
        ev->b0 = 0U;
        QACTIVE_POST(AO_Sensor, &ev->super, &me->super);
        bsp_uart_write("OK: sent late BUS_DONE to Sensor\r\n");
    } else {
        bsp_uart_write("Unknown command. Type 'help'.\r\n");
    }
    return 0U;
}

static QState Con_initial(Console * const me, void const * const par) {
    Q_UNUSED_PAR(par);
    static QEvt const startEvt = QEVT_INITIALIZER(CONSOLE_START_SIG);
    QACTIVE_POST(&me->super, &startEvt, &me->super);
    return Q_TRAN(&Con_waitBus);
}

static QState Con_common(Console * const me, QEvt const * const e) {
    Q_UNUSED_PAR(me);
    switch (e->sig) {
    case PRINT_LINE_SIG:
        bsp_uart_write(Q_EVT_CAST(LineEvt)->text);
        return Q_HANDLED();
    case PRINT_CONST_SIG:
        bsp_uart_write((const char *)(uintptr_t)Q_EVT_CAST(SmallEvt)->u0);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Con_waitBus(Console * const me, QEvt const * const e) {
    char line[112];
    switch (e->sig) {
    case CONSOLE_START_SIG:
        bsp_uart_write("\r\n=== STM32 Incident Recorder (v5.0 qpc) FW git=");
        bsp_uart_write(bsp_fw_hash());
        bsp_uart_write(" ===\r\n");
        me->isBoot = 1U;
        con_start_selftest(me);
        return Q_HANDLED();
    case CMD_LINE_SIG:
        (void)QActive_defer(&me->super, &me->deferQ, e);
        bsp_set_defer_min((uint8_t)me->deferQ.nMin);
        return Q_HANDLED();
    case BUS_DONE_SIG: {
        SmallEvt const * const d = Q_EVT_CAST(SmallEvt);
        bus_status_t st = (bus_status_t)(int8_t)d->b0;
        if (d->b1 == ST_TAG_DIAG_NACK) {
            snprintf(line, sizeof(line), "[DIAG] I2C probe addr=0x69 result=%s (%d)\r\n",
                     (st == BUS_ERR_NACK) ? "NACK" : ((st == BUS_OK) ? "ACK" : "ERR"), (int)st);
            bsp_uart_write(line);
            return Q_TRAN(&Con_ready);
        }
        if (d->b1 == ST_TAG_WHOAMI) {
            me->mpuId = (uint8_t)d->u2;
            me->mpuIdOk = (st == BUS_OK && me->mpuId == MPU6050_WHO_AM_I_EXPECTED) ? 1U : 0U;
            BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
            req->replyTo = &me->super;
            req->t0_us   = bsp_now_us();
            req->op      = BUS_OP_MEM_READ;
            req->addr7   = MPU6050_I2C_ADDR_DEFAULT;
            req->reg     = MPU6050_REG_ACCEL_XOUT_H;
            req->len     = 6U;
            req->tag     = ST_TAG_ACCEL;
            QACTIVE_POST(AO_Bus, &req->super, &me->super);
            return Q_HANDLED();
        }
        if (d->b1 == ST_TAG_ACCEL) {
            mpu6050_raw_t raw = { d->ax, d->ay, d->az };
            mpu6050_mg_t mg = {0, 0, 0, 0};
            if (st == BUS_OK) { mpu6050_raw_to_mg(&raw, &mg); }
            me->mpuOk = (me->mpuIdOk && st == BUS_OK &&
                         mg.mag_mg >= 850U && mg.mag_mg <= 1150U) ? 1U : 0U;
            snprintf(line, sizeof(line),
                     "[SELFTEST] MPU6050 id=0x%02X raw=(%d,%d,%d) mag_mg=%lu status=%s\r\n",
                     (unsigned)me->mpuId, (int)raw.ax, (int)raw.ay, (int)raw.az,
                     (unsigned long)mg.mag_mg, me->mpuOk ? "PASS" : "FAIL");
            bsp_uart_write(line);
            BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
            req->replyTo = &me->super;
            req->t0_us   = bsp_now_us();
            req->op      = BUS_OP_PROBE;
            req->addr7   = SSD1306_I2C_ADDR_DEFAULT;
            req->len     = 0U;
            req->tag     = ST_TAG_OLED;
            QACTIVE_POST(AO_Bus, &req->super, &me->super);
            return Q_HANDLED();
        }
        if (d->b1 == ST_TAG_OLED) {
            me->oledOk = (st == BUS_OK) ? 1U : 0U;
            snprintf(line, sizeof(line), "[SELFTEST] SSD1306 addr=0x3C status=%s\r\n",
                     me->oledOk ? "PASS" : "FAIL");
            bsp_uart_write(line);
            uint16_t ldr_raw = 0U;
            bus_status_t st_ldr = bsp_adc_read(&ldr_raw);
            uint16_t mv = (uint16_t)(((uint32_t)ldr_raw * 3300U) / 4095U);
            uint8_t pct = (uint8_t)(((uint32_t)ldr_raw * 100U) / 4095U);
            uint8_t ldr_ok = (st_ldr == BUS_OK && ldr_raw <= 4095U) ? 1U : 0U;
            snprintf(line, sizeof(line), "[SELFTEST] LDR raw=%u mv=%u pct=%u status=%s\r\n",
                     (unsigned)ldr_raw, (unsigned)mv, (unsigned)pct, ldr_ok ? "PASS" : "FAIL");
            bsp_uart_write(line);
            uint8_t all = (me->mpuOk && me->oledOk && ldr_ok) ? 1U : 0U;
            snprintf(line, sizeof(line), "[SELFTEST] RESULT=%s\r\n", all ? "PASS" : "FAIL");
            bsp_uart_write(line);
            if (me->isBoot != 0U) {
                me->isBoot = 0U;
                bsp_uart_write("[BOOT] MPU=0x68 | State=DISARMED | Type 'help' or press BTN\r\n");
                bsp_perf_reset();
            }
            return Q_TRAN(&Con_ready);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&Con_common);
    }
}

static QState Con_ready(Console * const me, QEvt const * const e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        (void)QActive_recall(&me->super, &me->deferQ);
        return Q_HANDLED();
    case CMD_LINE_SIG: {
        uint32_t t0 = bsp_now_us();
        char cmd[LINE_EVT_MAX];
        memcpy(cmd, Q_EVT_CAST(LineEvt)->text, sizeof(cmd));
        cmd[LINE_EVT_MAX - 1U] = '\0';
        uint8_t wait = con_exec(me, cmd);
        bsp_stat_cli(bsp_now_us() - t0);
        if (wait != 0U) {
            return Q_TRAN(&Con_waitBus);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&Con_common);
    }
}
