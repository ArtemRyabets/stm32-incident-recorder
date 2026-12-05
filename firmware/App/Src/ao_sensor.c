#include "app_ao.h"

#define SENSOR_MPU_ADDR       0x68U
#define SENSOR_MPU_FAULT_ADDR 0x69U
#define SENSOR_ERR_LIMIT      3U /* LR5 §9.3.7: 3 periods to fault */

typedef struct {
    QActive super;
    QTimeEvt tickTe;
    QTimeEvt retryTe;
    uint32_t periodMs;
    uint32_t tickStartUs;
    int16_t  lastAx, lastAy, lastAz;
    uint8_t  errRun;
    uint8_t  faultMpu;
} Sensor;

static Sensor l_sensor;
QActive * const AO_Sensor = &l_sensor.super;

static QState Sensor_initial(Sensor * const me, void const * const par);
static QState Sensor_active(Sensor * const me, QEvt const * const e);
static QState Sensor_idle(Sensor * const me, QEvt const * const e);
static QState Sensor_reading(Sensor * const me, QEvt const * const e);
static QState Sensor_fault(Sensor * const me, QEvt const * const e);

void Sensor_ctor(void) {
    QActive_ctor(&l_sensor.super, Q_STATE_CAST(&Sensor_initial));
    QTimeEvt_ctorX(&l_sensor.tickTe,  &l_sensor.super, SENSOR_TICK_SIG,  0U);
    QTimeEvt_ctorX(&l_sensor.retryTe, &l_sensor.super, SENSOR_RETRY_SIG, 0U);
    l_sensor.periodMs = 200U;
    l_sensor.lastAx = 0; l_sensor.lastAy = 0; l_sensor.lastAz = 16384;
    l_sensor.errRun = 0U;
    l_sensor.faultMpu = 0U;
}

static void sensor_post_mpu_read(Sensor * const me, uint8_t tag) {
    BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
    req->replyTo = &me->super;
    req->t0_us   = bsp_now_us();
    req->op      = BUS_OP_MEM_READ;
    req->addr7   = (me->faultMpu != 0U) ? SENSOR_MPU_FAULT_ADDR : SENSOR_MPU_ADDR;
    req->reg     = MPU6050_REG_ACCEL_XOUT_H;
    req->len     = 6U;
    req->tag     = tag;
    QACTIVE_POST(AO_Bus, &req->super, &me->super);
}

static void sensor_publish_sample(Sensor * const me, int16_t ax, int16_t ay, int16_t az) {
    uint16_t ldr = 0U;
    (void)bsp_adc_read(&ldr);
    uint32_t t1 = bsp_now_us();
    bsp_stat_sensors(t1 - me->tickStartUs);

    SmallEvt *ev = Q_NEW(SmallEvt, SAMPLE_READY_SIG);
    ev->u0 = me->tickStartUs;
    ev->ax = ax;
    ev->ay = ay;
    ev->az = az;
    ev->u2 = ldr;
    QACTIVE_PUBLISH(&ev->super, &me->super);

    bsp_load_update();
    bsp_probe_tick_off();
    bsp_stat_tick(bsp_now_us() - me->tickStartUs);
}

static QState Sensor_initial(Sensor * const me, void const * const par) {
    Q_UNUSED_PAR(par);
    QTimeEvt_armX(&me->tickTe, MS_TO_TICKS(me->periodMs), MS_TO_TICKS(me->periodMs));
    return Q_TRAN(&Sensor_idle);
}

/* Superstate for runtime configuration commands */
static QState Sensor_active(Sensor * const me, QEvt const * const e) {
    switch (e->sig) {
    case SENSOR_SET_PERIOD_SIG: {
        uint32_t ms = Q_EVT_CAST(SmallEvt)->u0;
        me->periodMs = ms;
        bsp_set_period_meta(ms);
        (void)QTimeEvt_disarm(&me->tickTe);
        QTimeEvt_armX(&me->tickTe, MS_TO_TICKS(ms), MS_TO_TICKS(ms));
        return Q_HANDLED();
    }
    case SENSOR_SET_FAULT_SIG: {
        me->faultMpu = Q_EVT_CAST(SmallEvt)->b0;
        bsp_set_fault_mpu_meta(me->faultMpu);
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Sensor_idle(Sensor * const me, QEvt const * const e) {
    switch (e->sig) {
    case SENSOR_TICK_SIG: {
        bsp_probe_tick_on();
        me->tickStartUs = bsp_now_us();
        bsp_period_mark(me->tickStartUs);

#ifdef APP_MUTEX_BUS
        /* Scenario 9.3.1: intentionally wrong mutex access directly on I2C1 */
        uint8_t rx[6] = {0};
        uint8_t addr = (me->faultMpu != 0U) ? SENSOR_MPU_FAULT_ADDR : SENSOR_MPU_ADDR;
        bsp_mutex_i2c_lock(1U);
        bus_status_t st = bsp_i2c_xfer(BUS_OP_MEM_READ, addr, MPU6050_REG_ACCEL_XOUT_H, (const uint8_t *)0, rx, 6U);
        bsp_mutex_i2c_unlock();
        if (st == BUS_OK) {
            me->lastAx = (int16_t)(((uint16_t)rx[0] << 8) | rx[1]);
            me->lastAy = (int16_t)(((uint16_t)rx[2] << 8) | rx[3]);
            me->lastAz = (int16_t)(((uint16_t)rx[4] << 8) | rx[5]);
            me->errRun = 0U;
        } else {
            bsp_inc_mpu_err();
        }
        sensor_publish_sample(me, me->lastAx, me->lastAy, me->lastAz);
        return Q_HANDLED();
#else
        sensor_post_mpu_read(me, 0U);
        return Q_TRAN(&Sensor_reading);
#endif
    }
    case BUS_DONE_SIG:
        /* Late unexpected reply in idle: safely ignored (LR5 §9.3.6) */
        bsp_inc_unexp_ignored();
        return Q_HANDLED();
    default:
        return Q_SUPER(&Sensor_active);
    }
}

static QState Sensor_reading(Sensor * const me, QEvt const * const e) {
    switch (e->sig) {
    case BUS_DONE_SIG: {
        SmallEvt const * const d = Q_EVT_CAST(SmallEvt);
        uint32_t now = bsp_now_us();
        bsp_stat_i2c_wait(d->u1 - d->u0, now - d->u0);
        bus_status_t st = (bus_status_t)(int8_t)d->b0;
        if (st == BUS_OK) {
            me->lastAx = d->ax;
            me->lastAy = d->ay;
            me->lastAz = d->az;
            me->errRun = 0U;
            sensor_publish_sample(me, me->lastAx, me->lastAy, me->lastAz);
            return Q_TRAN(&Sensor_idle);
        }
        bsp_inc_mpu_err();
        me->errRun++;
        sensor_publish_sample(me, me->lastAx, me->lastAy, me->lastAz);
        if (me->errRun >= SENSOR_ERR_LIMIT) {
            return Q_TRAN(&Sensor_fault);
        }
        return Q_TRAN(&Sensor_idle);
    }
    default:
        return Q_SUPER(&Sensor_active);
    }
}

static QState Sensor_fault(Sensor * const me, QEvt const * const e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        console_post_const(&me->super, "[FAULT] MPU6050 not responding\r\n");
        QTimeEvt_armX(&me->retryTe, MS_TO_TICKS(100U), MS_TO_TICKS(100U));
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->retryTe);
        me->errRun = 0U;
        return Q_HANDLED();
    case SENSOR_TICK_SIG:
        /* Keep periodic LDR sampling & jitter tracking alive during MPU fault */
        bsp_probe_tick_on();
        me->tickStartUs = bsp_now_us();
        bsp_period_mark(me->tickStartUs);
        bsp_inc_mpu_err();
        sensor_publish_sample(me, me->lastAx, me->lastAy, me->lastAz);
        return Q_HANDLED();
    case SENSOR_RETRY_SIG:
        sensor_post_mpu_read(me, 1U);
        return Q_HANDLED();
    case BUS_DONE_SIG: {
        SmallEvt const * const d = Q_EVT_CAST(SmallEvt);
        bus_status_t st = (bus_status_t)(int8_t)d->b0;
        if (st == BUS_OK) {
            me->lastAx = d->ax;
            me->lastAy = d->ay;
            me->lastAz = d->az;
            console_post_const(&me->super, "[FAULT] MPU6050 recovered\r\n");
            return Q_TRAN(&Sensor_idle);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&Sensor_active);
    }
}
