#include "app_ao.h"
#include <string.h>

#define BUS_ERR_THRESHOLD 3U
#define BUS_MPU_FAULT_ADDR 0x69U

typedef struct {
    QActive super;
    QTimeEvt recoverTe;
    uint8_t errRun;
    uint8_t injectFault;
} Bus;

static Bus l_bus;
#ifdef APP_DIAG
volatile uint32_t g_dg_bus_disp = 0U;
#endif
QActive * const AO_Bus = &l_bus.super;

static QState Bus_initial(Bus * const me, void const * const par);
static QState Bus_serving(Bus * const me, QEvt const * const e);
static QState Bus_fault(Bus * const me, QEvt const * const e);

void Bus_ctor(void) {
    QActive_ctor(&l_bus.super, Q_STATE_CAST(&Bus_initial));
    QTimeEvt_ctorX(&l_bus.recoverTe, &l_bus.super, BUS_RECOVER_SIG, 0U);
    l_bus.errRun = 0U;
    l_bus.injectFault = 0U;
}

static void bus_send_done(BusReqEvt const * const req,
                          bus_status_t st, uint32_t t_xfer_start,
                          const uint8_t *rx, uint8_t rx_len) {
    if (req->replyTo == (QActive *)0) {
        return;
    }
    SmallEvt *done = Q_NEW(SmallEvt, BUS_DONE_SIG);
    done->u0 = req->t0_us;
    done->u1 = t_xfer_start;
    done->b0 = (uint8_t)st;
    done->b1 = req->tag;
    done->b2 = req->op;
    done->b3 = rx_len;
    if (rx != (const uint8_t *)0 && rx_len >= 6U) {
        done->ax = (int16_t)(((uint16_t)rx[0] << 8) | rx[1]);
        done->ay = (int16_t)(((uint16_t)rx[2] << 8) | rx[3]);
        done->az = (int16_t)(((uint16_t)rx[4] << 8) | rx[5]);
    } else if (rx != (const uint8_t *)0 && rx_len >= 1U) {
        done->u2 = (uint16_t)rx[0];
    } else {
        done->ax = 0; done->ay = 0; done->az = 0; done->u2 = 0U;
    }
    QACTIVE_POST(req->replyTo, &done->super, (void *)0);
}

static QState Bus_initial(Bus * const me, void const * const par) {
    Q_UNUSED_PAR(par);
    return Q_TRAN(&Bus_serving);
}

static QState Bus_serving(Bus * const me, QEvt const * const e) {
    switch (e->sig) {
    case BUS_SET_FAULT_SIG: {
        me->injectFault = Q_EVT_CAST(SmallEvt)->b0;
        bsp_set_fault_bus_meta(me->injectFault);
        return Q_HANDLED();
    }
    case BUS_REQ_SIG: {
        BusReqEvt const * const req = Q_EVT_CAST(BusReqEvt);
        uint32_t t_start = bsp_now_us();
        uint8_t rx[8] = {0};
        bus_status_t st;

#ifdef APP_BLOCK_HANDLER
        /* Scenario 9.3.2: intentional blocking in AO_Bus handler */
        bsp_delay_ms_mutant(5U);
#endif
        if (me->injectFault != 0U) {
            st = BUS_ERR_IO;
        } else {
            st = bsp_i2c_xfer(req->op, req->addr7, req->reg, req->data, rx, req->len);
        }

        if (req->replyTo == AO_Display) { DG_INC(g_dg_bus_disp); }
        bus_send_done(req, st, t_start, rx, (req->op == BUS_OP_MEM_READ) ? req->len : 0U);

        /* Intentional NACK probes (0x69) belong to Sensor/diag, not bus-wide fault */
        uint8_t is_bus_fault = (st != BUS_OK && req->addr7 != BUS_MPU_FAULT_ADDR) ? 1U : 0U;
        if (is_bus_fault != 0U) {
            bsp_inc_bus_err();
            if (++me->errRun >= BUS_ERR_THRESHOLD) {
                return Q_TRAN(&Bus_fault);
            }
        } else if (st == BUS_OK) {
            me->errRun = 0U;
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Bus_fault(Bus * const me, QEvt const * const e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        bsp_i2c_recover();
        console_post_const(&me->super, "[BUS] fault -> recovering\r\n");
        QTimeEvt_armX(&me->recoverTe, MS_TO_TICKS(10U), MS_TO_TICKS(10U));
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->recoverTe);
        me->errRun = 0U;
        return Q_HANDLED();
    case BUS_SET_FAULT_SIG:
        me->injectFault = Q_EVT_CAST(SmallEvt)->b0;
        bsp_set_fault_bus_meta(me->injectFault);
        return Q_HANDLED();
    case BUS_REQ_SIG: {
        /* Immediately reply with error so clients never hang */
        BusReqEvt const * const req = Q_EVT_CAST(BusReqEvt);
        bus_send_done(req, BUS_ERR_IO, bsp_now_us(), (const uint8_t *)0, 0U);
        return Q_HANDLED();
    }
    case BUS_RECOVER_SIG:
        if (me->injectFault == 0U) {
            bsp_i2c_recover();
            console_post_const(&me->super, "[BUS] recovered\r\n");
            return Q_TRAN(&Bus_serving);
        }
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}