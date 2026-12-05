#include "app_ao.h"

typedef struct {
    QActive super;
    QTimeEvt wakeTe;
    uint32_t hogMs;
} Hog;

static Hog l_hog;
QActive * const AO_Hog = &l_hog.super;

static QState Hog_initial(Hog * const me, void const * const par);
static QState Hog_idle(Hog * const me, QEvt const * const e);
static QState Hog_busy(Hog * const me, QEvt const * const e);

void Hog_ctor(void) {
    QActive_ctor(&l_hog.super, Q_STATE_CAST(&Hog_initial));
    QTimeEvt_ctorX(&l_hog.wakeTe, &l_hog.super, HOG_WAKE_SIG, 0U);
    l_hog.hogMs = 0U;
}

#ifdef APP_STACK_OVF
static __attribute__((noinline)) uint32_t hog_ovf_fill(uint32_t d) {
    volatile uint8_t b[8];
    for (uint32_t i = 0U; i < sizeof(b); i++) { b[i] = 0x5AU; }
    return (d == 0U) ? b[0] : (hog_ovf_fill(d - 1U) + b[7]);
}
#endif

static QState Hog_initial(Hog * const me, void const * const par) {
    Q_UNUSED_PAR(par);
    return Q_TRAN(&Hog_idle);
}

static QState Hog_idle(Hog * const me, QEvt const * const e) {
    switch (e->sig) {
    case HOG_SET_SIG: {
        me->hogMs = Q_EVT_CAST(SmallEvt)->u0;
        bsp_set_hog_meta(me->hogMs);
        if (me->hogMs > 0U) {
            return Q_TRAN(&Hog_busy);
        }
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Hog_busy(Hog * const me, QEvt const * const e) {
    static QEvt const stepEvt = QEVT_INITIALIZER(HOG_STEP_SIG);
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QACTIVE_POST(&me->super, &stepEvt, &me->super);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->wakeTe);
        return Q_HANDLED();
    case HOG_SET_SIG: {
        me->hogMs = Q_EVT_CAST(SmallEvt)->u0;
        bsp_set_hog_meta(me->hogMs);
        if (me->hogMs == 0U) {
            return Q_TRAN(&Hog_idle);
        }
        return Q_HANDLED();
    }
    case HOG_STEP_SIG:
    case HOG_WAKE_SIG: {
#ifdef APP_STACK_OVF
        static uint32_t s_d = 0U;
        (void)hog_ovf_fill(++s_d);
        QTimeEvt_armX(&me->wakeTe, MS_TO_TICKS(10U), 0U);
        return Q_HANDLED();
#else
        if (me->hogMs == 0U) {
            return Q_TRAN(&Hog_idle);
        }
        if (me->hogMs >= 500U) {
            /* Starvation scenario (LR5 §9.2): continuously self-post */
            bsp_spin_ms(2U);
            QACTIVE_POST(&me->super, &stepEvt, &me->super);
        } else {
            bsp_spin_ms(me->hogMs);
            QTimeEvt_armX(&me->wakeTe, MS_TO_TICKS(500U - me->hogMs), 0U);
        }
        return Q_HANDLED();
#endif
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}
