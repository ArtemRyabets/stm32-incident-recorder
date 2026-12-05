#include "app_ao.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    QActive super;
    Recorder rec;
    int16_t  lastAx, lastAy, lastAz;
    uint16_t lastLdr;
    uint8_t  blink;
} Controller;

static Controller l_ctrl;
QActive * const AO_Controller = &l_ctrl.super;

static QState Ctrl_initial(Controller * const me, void const * const par);
static QState Ctrl_active(Controller * const me, QEvt const * const e);
static QState Ctrl_disarmed(Controller * const me, QEvt const * const e);
static QState Ctrl_guarded(Controller * const me, QEvt const * const e);
static QState Ctrl_armed(Controller * const me, QEvt const * const e);
static QState Ctrl_alert(Controller * const me, QEvt const * const e);

void Controller_ctor(void) {
    QActive_ctor(&l_ctrl.super, Q_STATE_CAST(&Ctrl_initial));
    rec_init(&l_ctrl.rec);
    l_ctrl.lastAx = 0; l_ctrl.lastAy = 0; l_ctrl.lastAz = 16384;
    l_ctrl.lastLdr = 0U;
    l_ctrl.blink = 0U;
}

static void ctrl_post_oled(Controller * const me) {
    SmallEvt *ev = Q_NEW(SmallEvt, OLED_SNAP_SIG);
    const RecEvent *last = rec_get_last_event(&me->rec);
    ev->b0 = (uint8_t)me->rec.state;
    ev->b1 = (last != (const RecEvent *)0) ? 1U : 0U;
    ev->b2 = (last != (const RecEvent *)0) ? (uint8_t)last->trigger : 0U;
    ev->u0 = me->rec.last_delta_acc;
    ev->u1 = (uint32_t)me->rec.total_events | ((uint32_t)((last != (const RecEvent *)0) ? last->id : 0U) << 16);
    ev->u2 = me->lastLdr;
    /* Знімок стану: новий знімок замінює старий, тож втрата проміжного
     * допустима. Запас 1 місце в черзі Display лишається для BUS_DONE від Bus
     * (у Display не більше одного запиту до шини одночасно). Без запасу
     * в S3 черга Display (4) переповнилась -> Q_onError qf_port 130. */
    if (!QACTIVE_POST_X(AO_Display, &ev->super, 1U, &me->super)) {
        bsp_inc_lost_snap();
    }
}

static void ctrl_post_state_msg(Controller * const me, RecState prev, RecState cur) {
    uint32_t t0 = bsp_now_us();
    char buf[LINE_EVT_MAX];
    snprintf(buf, sizeof(buf), "[STATE] %s -> %s\r\n", rec_state_str(prev), rec_state_str(cur));
    console_post_line(&me->super, buf);
    bsp_stat_msg(bsp_now_us() - t0);
}

static void ctrl_post_alert_msg(Controller * const me, const RecEvent *ev) {
    uint32_t t0 = bsp_now_us();
    char buf[LINE_EVT_MAX];
    snprintf(buf, sizeof(buf), "[ALERT #%u] t=%lu ms | TRIG=%s | dACC=%lu | LDR=%u\r\n",
             (unsigned)ev->id, (unsigned long)ev->uptime_ms,
             rec_trigger_str(ev->trigger), (unsigned long)ev->delta_acc,
             (unsigned)ev->ldr);
    console_post_line(&me->super, buf);
    bsp_stat_msg(bsp_now_us() - t0);
}

/* Той самий текст відповіді на arm, що в ЛР3-ЛР4 */
static void ctrl_post_armed_ok(Controller * const me) {
    char buf[LINE_EVT_MAX];
    snprintf(buf, sizeof(buf), "OK: ARMED (base LDR=%u, ACC=(%d,%d,%d))\r\n",
             (unsigned)me->rec.base_ldr, (int)me->rec.base_ax, (int)me->rec.base_ay, (int)me->rec.base_az);
    console_post_line(&me->super, buf);
}

static void ctrl_update_leds(Controller * const me) {
    uint32_t t0 = bsp_now_us();
    uint8_t arm = (me->rec.state == REC_STATE_ARMED || me->rec.state == REC_STATE_ALERT) ? 1U : 0U;
    uint8_t al  = (me->rec.state == REC_STATE_ALERT && me->blink != 0U) ? 1U : 0U;
    bsp_leds_set(arm, al);
    bsp_stat_leds(bsp_now_us() - t0);
}

static uint8_t ctrl_btn_debounce(Controller * const me, uint32_t now_ms) {
    bsp_btn_irq_clear();
    if ((now_ms - me->rec.btn_last_ms) >= 250U) {
        me->rec.btn_last_ms = now_ms;
        return 1U;
    }
    return 0U;
}

static void ctrl_handle_cmd(Controller * const me, SmallEvt const * const ce) {
    char buf[80];
    uint32_t now_ms = bsp_tick_ms();
    switch (ce->b0) {
    case REC_CMD_STATUS:
        snprintf(buf, sizeof(buf), "State=%s | Events=%u | t=%lu ms\r\n",
                 rec_state_str(me->rec.state), (unsigned)me->rec.total_events, (unsigned long)now_ms);
        console_post_line(&me->super, buf);
        snprintf(buf, sizeof(buf), "Sensors: ACC=(%d,%d,%d) dACC=%lu | LDR=%u (base=%u)\r\n",
                 (int)me->lastAx, (int)me->lastAy, (int)me->lastAz,
                 (unsigned long)me->rec.last_delta_acc, (unsigned)me->lastLdr, (unsigned)me->rec.base_ldr);
        console_post_line(&me->super, buf);
        snprintf(buf, sizeof(buf), "Thresholds: shock=%lu | light=%u\r\n",
                 (unsigned long)me->rec.shock_thresh, (unsigned)me->rec.light_thresh);
        console_post_line(&me->super, buf);
        break;
    case REC_CMD_LOG:
        if (me->rec.log_count == 0U) {
            console_post_const(&me->super, "Log is empty.\r\n");
        } else {
            snprintf(buf, sizeof(buf), "=== Incident Log (%u stored / %u total) ===\r\n",
                     (unsigned)me->rec.log_count, (unsigned)me->rec.total_events);
            console_post_line(&me->super, buf);
            uint8_t start = (uint8_t)((me->rec.log_head + REC_LOG_CAPACITY - me->rec.log_count) % REC_LOG_CAPACITY);
            for (uint8_t i = 0U; i < me->rec.log_count; i++) {
                const RecEvent *ev = &me->rec.log[(start + i) % REC_LOG_CAPACITY];
                snprintf(buf, sizeof(buf), "  #%u | t=%lu ms | TRIG=%-5s | dACC=%lu | LDR=%u\r\n",
                         (unsigned)ev->id, (unsigned long)ev->uptime_ms,
                         rec_trigger_str(ev->trigger), (unsigned long)ev->delta_acc, (unsigned)ev->ldr);
                console_post_line(&me->super, buf);
            }
        }
        break;
    case REC_CMD_CLEAR:
        rec_clear_log(&me->rec);
        ctrl_post_oled(me);
        console_post_const(&me->super, "OK: Log cleared.\r\n");
        break;
    case REC_CMD_SET_SHOCK:
        me->rec.shock_thresh = ce->u0;
        snprintf(buf, sizeof(buf), "OK: shock_thresh=%lu\r\n", (unsigned long)ce->u0);
        console_post_line(&me->super, buf);
        break;
    case REC_CMD_SET_LIGHT:
        me->rec.light_thresh = (uint16_t)ce->u0;
        snprintf(buf, sizeof(buf), "OK: light_thresh=%u\r\n", (unsigned)ce->u0);
        console_post_line(&me->super, buf);
        break;
    default:
        break;
    }
}

static QState Ctrl_initial(Controller * const me, void const * const par) {
    Q_UNUSED_PAR(par);
    QActive_subscribe(&me->super, SAMPLE_READY_SIG);
    return Q_TRAN(&Ctrl_disarmed);
}

/* Top superstate: common commands & sample reception (behavioral inheritance) */
static QState Ctrl_active(Controller * const me, QEvt const * const e) {
    switch (e->sig) {
    case CMD_REC_SIG: {
        SmallEvt const * const ce = Q_EVT_CAST(SmallEvt);
        if (ce->b0 == REC_CMD_ACK) {
            console_post_const(&me->super, "No active ALERT.\r\n");
            return Q_HANDLED();
        }
        ctrl_handle_cmd(me, ce);
        return Q_HANDLED();
    }
    case SAMPLE_READY_SIG: {
        uint32_t t0 = bsp_now_us();
        SmallEvt const * const s = Q_EVT_CAST(SmallEvt);
        me->lastAx = s->ax; me->lastAy = s->ay; me->lastAz = s->az;
        me->lastLdr = s->u2;
        (void)rec_step(&me->rec, bsp_tick_ms(), s->ax, s->ay, s->az, s->u2, 0U);
#ifdef APP_LONG_RTC
        /* Scenario 9.3.3: intentional 30 ms busy work inside RTC step */
        bsp_spin_ms(30U);
#endif
        bsp_stat_rec(bsp_now_us() - t0);
        ctrl_update_leds(me);
        ctrl_post_oled(me);
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Ctrl_disarmed(Controller * const me, QEvt const * const e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        rec_disarm(&me->rec);
        ctrl_update_leds(me);
        ctrl_post_oled(me);
        return Q_HANDLED();
    case BTN_PRESS_SIG: {
        uint32_t t_start = bsp_now_us();
        uint32_t t_isr = Q_EVT_CAST(SmallEvt)->u0;
        uint8_t ok = ctrl_btn_debounce(me, bsp_tick_ms());
        uint32_t t_acc = bsp_now_us();
        bsp_stat_rec(t_acc - t_start);
        bsp_evt_add(EVT_BTN_PRESS, t_isr);
        if (ok != 0U) {
            rec_arm(&me->rec, me->lastAx, me->lastAy, me->lastAz, me->lastLdr);
            ctrl_update_leds(me);
            uint32_t t_led = bsp_now_us();
            bsp_stat_btn(t_start - t_isr, t_acc - t_isr, t_led - t_isr, 1U);
            bsp_evt_add(EVT_BTN_ACCEPT, t_acc);
            bsp_evt_add(EVT_LED_UPDATE, t_led);
            ctrl_post_state_msg(me, REC_STATE_DISARMED, REC_STATE_ARMED);
            return Q_TRAN(&Ctrl_armed);
        }
        bsp_stat_btn(t_start - t_isr, 0U, 0U, 0U);
        return Q_HANDLED();
    }
    case CMD_REC_SIG: {
        SmallEvt const * const ce = Q_EVT_CAST(SmallEvt);
        if (ce->b0 == REC_CMD_ARM) {
            rec_arm(&me->rec, me->lastAx, me->lastAy, me->lastAz, me->lastLdr);
            ctrl_post_armed_ok(me);
            return Q_TRAN(&Ctrl_armed);
        }
        if (ce->b0 == REC_CMD_DISARM) {
            console_post_const(&me->super, "OK: DISARMED\r\n");
            return Q_HANDLED();
        }
        return Q_SUPER(&Ctrl_active);
    }
    default:
        return Q_SUPER(&Ctrl_active);
    }
}

/* Composite superstate for ARMED & ALERT: handles CMD_DISARM once! */
static QState Ctrl_guarded(Controller * const me, QEvt const * const e) {
    switch (e->sig) {
    case CMD_REC_SIG: {
        SmallEvt const * const ce = Q_EVT_CAST(SmallEvt);
        if (ce->b0 == REC_CMD_DISARM) {
            console_post_const(&me->super, "OK: DISARMED\r\n");
            return Q_TRAN(&Ctrl_disarmed);
        }
        if (ce->b0 == REC_CMD_ARM) {
            rec_arm(&me->rec, me->lastAx, me->lastAy, me->lastAz, me->lastLdr);
            ctrl_post_armed_ok(me);
            return Q_TRAN(&Ctrl_armed);
        }
        return Q_SUPER(&Ctrl_active);
    }
    default:
        return Q_SUPER(&Ctrl_active);
    }
}

static QState Ctrl_armed(Controller * const me, QEvt const * const e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->blink = 0U;
        ctrl_update_leds(me);
        ctrl_post_oled(me);
        return Q_HANDLED();
    case BTN_PRESS_SIG: {
        uint32_t t_start = bsp_now_us();
        uint32_t t_isr = Q_EVT_CAST(SmallEvt)->u0;
        uint8_t ok = ctrl_btn_debounce(me, bsp_tick_ms());
        uint32_t t_acc = bsp_now_us();
        bsp_stat_rec(t_acc - t_start);
        bsp_evt_add(EVT_BTN_PRESS, t_isr);
        if (ok != 0U) {
            rec_disarm(&me->rec);
            ctrl_update_leds(me);
            uint32_t t_led = bsp_now_us();
            bsp_stat_btn(t_start - t_isr, t_acc - t_isr, t_led - t_isr, 1U);
            bsp_evt_add(EVT_BTN_ACCEPT, t_acc);
            bsp_evt_add(EVT_LED_UPDATE, t_led);
            ctrl_post_state_msg(me, REC_STATE_ARMED, REC_STATE_DISARMED);
            return Q_TRAN(&Ctrl_disarmed);
        }
        bsp_stat_btn(t_start - t_isr, 0U, 0U, 0U);
        return Q_HANDLED();
    }
    case SAMPLE_READY_SIG: {
        uint32_t t0 = bsp_now_us();
        SmallEvt const * const s = Q_EVT_CAST(SmallEvt);
        me->lastAx = s->ax; me->lastAy = s->ay; me->lastAz = s->az;
        me->lastLdr = s->u2;
        uint8_t new_ev = rec_step(&me->rec, bsp_tick_ms(), s->ax, s->ay, s->az, s->u2, 0U);
#ifdef APP_LONG_RTC
        bsp_spin_ms(30U);
#endif
        bsp_stat_rec(bsp_now_us() - t0);
        if (new_ev != 0U) {
            const RecEvent *last = rec_get_last_event(&me->rec);
            bsp_evt_add(EVT_ALERT, bsp_now_us());
            if (last != (const RecEvent *)0) {
                ctrl_post_alert_msg(me, last);
            }
            static QEvt const alarmEvt = QEVT_INITIALIZER(ALARM_SIG);
            QACTIVE_PUBLISH(&alarmEvt, &me->super);
            return Q_TRAN(&Ctrl_alert);
        }
        ctrl_update_leds(me);
        ctrl_post_oled(me);
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&Ctrl_guarded);
    }
}

static QState Ctrl_alert(Controller * const me, QEvt const * const e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        me->blink = 1U;
        ctrl_update_leds(me);
        ctrl_post_oled(me);
        return Q_HANDLED();
    case SAMPLE_READY_SIG: {
        uint32_t t0 = bsp_now_us();
        SmallEvt const * const s = Q_EVT_CAST(SmallEvt);
        me->lastAx = s->ax; me->lastAy = s->ay; me->lastAz = s->az;
        me->lastLdr = s->u2;
        (void)rec_step(&me->rec, bsp_tick_ms(), s->ax, s->ay, s->az, s->u2, 0U);
        me->blink ^= 1U;
        bsp_stat_rec(bsp_now_us() - t0);
        ctrl_update_leds(me);
        ctrl_post_oled(me);
        return Q_HANDLED();
    }
    case BTN_PRESS_SIG: {
        uint32_t t_start = bsp_now_us();
        uint32_t t_isr = Q_EVT_CAST(SmallEvt)->u0;
        uint8_t ok = ctrl_btn_debounce(me, bsp_tick_ms());
        uint32_t t_acc = bsp_now_us();
        bsp_stat_rec(t_acc - t_start);
        bsp_evt_add(EVT_BTN_PRESS, t_isr);
        if (ok != 0U) {
            rec_ack(&me->rec, me->lastAx, me->lastAy, me->lastAz, me->lastLdr);
            ctrl_update_leds(me);
            uint32_t t_led = bsp_now_us();
            bsp_stat_btn(t_start - t_isr, t_acc - t_isr, t_led - t_isr, 1U);
            bsp_evt_add(EVT_BTN_ACCEPT, t_acc);
            bsp_evt_add(EVT_LED_UPDATE, t_led);
            ctrl_post_state_msg(me, REC_STATE_ALERT, REC_STATE_ARMED);
            return Q_TRAN(&Ctrl_armed);
        }
        bsp_stat_btn(t_start - t_isr, 0U, 0U, 0U);
        return Q_HANDLED();
    }
    case CMD_REC_SIG: {
        SmallEvt const * const ce = Q_EVT_CAST(SmallEvt);
        if (ce->b0 == REC_CMD_ACK) {
            rec_ack(&me->rec, me->lastAx, me->lastAy, me->lastAz, me->lastLdr);
            console_post_const(&me->super, "OK: ALERT acknowledged -> ARMED\r\n");
            return Q_TRAN(&Ctrl_armed);
        }
        return Q_SUPER(&Ctrl_guarded);
    }
    default:
        return Q_SUPER(&Ctrl_guarded);
    }
}