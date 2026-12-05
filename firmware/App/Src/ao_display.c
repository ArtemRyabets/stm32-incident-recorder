#include "app_ao.h"
#include <stdio.h>
#include <string.h>

#define DISP_OLED_ADDR 0x3CU
#define DISP_NUM_ROWS 4U

static const uint8_t l_pages[DISP_NUM_ROWS] = {0U, 2U, 4U, 6U};

typedef struct
{
    uint8_t state;
    uint8_t has_last;
    uint8_t last_trig;
    uint16_t total_events;
    uint16_t last_id;
    uint16_t ldr;
    uint32_t delta_acc;
} DispSnap;

typedef struct
{
    QActive super;
    char cache[DISP_NUM_ROWS][SSD1306_MAX_COLS + 1U];
    uint8_t valid[DISP_NUM_ROWS];
    uint8_t rowBuf[128];
    DispSnap cur;
    DispSnap pending;
    uint8_t hasPending;
    uint8_t loadOled;
    uint8_t rowIdx;
    uint8_t chunkIdx; /* 0 = команда вікна сторінки, далі блоки по OLED_CHUNK_BYTES байт */
    uint32_t t0Us;
} Display;

static Display l_disp;
#ifdef APP_DIAG
volatile uint32_t g_dg_disp_done = 0U;
volatile uint32_t g_dg_disp_idle = 0U;
volatile uint32_t g_dg_disp_post = 0U;
volatile uint32_t g_dg_disp_snap = 0U;
#endif
QActive *const AO_Display = &l_disp.super;

static QState Disp_initial(Display *const me, void const *const par);
static QState Disp_idle(Display *const me, QEvt const *const e);
static QState Disp_drawing(Display *const me, QEvt const *const e);

void Display_ctor(void)
{
    QActive_ctor(&l_disp.super, Q_STATE_CAST(&Disp_initial));
    memset(l_disp.valid, 0, sizeof(l_disp.valid));
    l_disp.hasPending = 0U;
    l_disp.loadOled = 0U;
}

static void disp_unpack(SmallEvt const *const ev, DispSnap *out)
{
    out->state = ev->b0;
    out->has_last = ev->b1;
    out->last_trig = ev->b2;
    out->delta_acc = ev->u0;
    out->total_events = (uint16_t)(ev->u1 & 0xFFFFU);
    out->last_id = (uint16_t)(ev->u1 >> 16);
    out->ldr = ev->u2;
}

static void disp_format_row(Display const *const me, uint8_t idx, char out[SSD1306_MAX_COLS + 1U])
{
    const DispSnap *s = &me->cur;
    switch (idx)
    {
    case 0U:
        snprintf(out, SSD1306_MAX_COLS + 1U, "INCIDENT RECORDER");
        break;
    case 1U:
        snprintf(out, SSD1306_MAX_COLS + 1U, "ST:%-8s EV:%u",
                 rec_state_str((RecState)s->state), (unsigned)s->total_events);
        break;
    case 2U:
        if (s->has_last != 0U)
        {
            snprintf(out, SSD1306_MAX_COLS + 1U, "LAST:%-5s #%u",
                     rec_trigger_str((RecTrigger)s->last_trig), (unsigned)s->last_id);
        }
        else
        {
            snprintf(out, SSD1306_MAX_COLS + 1U, "LAST:NONE");
        }
        break;
    default:
        snprintf(out, SSD1306_MAX_COLS + 1U, "LDR:%-4u dA:%lu",
                 (unsigned)s->ldr, (unsigned long)s->delta_acc);
        break;
    }
}

static uint8_t disp_start_next_dirty(Display *const me)
{
    char line[SSD1306_MAX_COLS + 1U];
    while (me->rowIdx < DISP_NUM_ROWS)
    {
        uint8_t idx = me->rowIdx;
        disp_format_row(me, idx, line);
        if (me->valid[idx] != 0U && strcmp(me->cache[idx], line) == 0)
        {
            me->rowIdx++;
            continue;
        }
        memcpy(me->cache[idx], line, sizeof(line));
        ssd1306_render_row_buf(line, me->rowBuf);
        me->chunkIdx = 0U;

        /* Send page window command (7 bytes) */
        BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
        req->replyTo = &me->super;
        req->t0_us = bsp_now_us();
        req->op = BUS_OP_WRITE;
        req->addr7 = DISP_OLED_ADDR;
        req->reg = 0U;
        req->len = 7U;
        req->tag = idx;
        req->data[0] = 0x00U;
        req->data[1] = 0x21U;
        req->data[2] = 0x00U;
        req->data[3] = 0x7FU;
        req->data[4] = 0x22U;
        req->data[5] = l_pages[idx];
        req->data[6] = l_pages[idx];
        DG_INC(g_dg_disp_post);
        QACTIVE_POST(AO_Bus, &req->super, &me->super);
        return 1U;
    }
    return 0U;
}

#ifdef APP_MUTEX_BUS
/* Scenario 9.3.1: intentionally wrong variant holding I2C mutex for whole row */
static void disp_draw_mutex_sync(Display *const me)
{
    char line[SSD1306_MAX_COLS + 1U];
    for (uint8_t idx = 0U; idx < DISP_NUM_ROWS; idx++)
    {
        disp_format_row(me, idx, line);
        if (me->valid[idx] != 0U && strcmp(me->cache[idx], line) == 0)
        {
            continue;
        }
        memcpy(me->cache[idx], line, sizeof(line));
        ssd1306_render_row_buf(line, me->rowBuf);
        uint8_t cmd[7] = {0x00U, 0x21U, 0x00U, 0x7FU, 0x22U, l_pages[idx], l_pages[idx]};
        uint8_t chunk[OLED_CHUNK_BYTES + 1U];
        chunk[0] = 0x40U;
        bsp_mutex_i2c_lock(0U);
        (void)bsp_i2c_xfer(BUS_OP_WRITE, DISP_OLED_ADDR, 0U, cmd, (uint8_t *)0, 7U);
        for (uint8_t off = 0U; off < 128U; off = (uint8_t)(off + OLED_CHUNK_BYTES))
        {
            memcpy(&chunk[1], &me->rowBuf[off], OLED_CHUNK_BYTES);
            (void)bsp_i2c_xfer(BUS_OP_WRITE, DISP_OLED_ADDR, 0U, chunk, (uint8_t *)0, OLED_CHUNK_BYTES + 1U);
        }
        bsp_mutex_i2c_unlock();
        me->valid[idx] = 1U;
    }
}
#endif

static QState Disp_initial(Display *const me, void const *const par)
{
    Q_UNUSED_PAR(par);
    return Q_TRAN(&Disp_idle);
}

static QState Disp_idle(Display *const me, QEvt const *const e)
{
    switch (e->sig)
    {
    case OLED_SET_LOAD_SIG:
        me->loadOled = Q_EVT_CAST(SmallEvt)->b0;
        bsp_set_load_oled_meta(me->loadOled);
        return Q_HANDLED();
    case OLED_SNAP_SIG:
    {
        disp_unpack(Q_EVT_CAST(SmallEvt), &me->cur);
        me->t0Us = bsp_now_us();
        if (me->loadOled != 0U)
        {
            me->valid[3] = 0U; /* S3: force row 6 (LDR) redraw every tick */
        }
#ifdef APP_MUTEX_BUS
        disp_draw_mutex_sync(me);
        uint32_t t1 = bsp_now_us();
        bsp_stat_oled(t1 - me->t0Us);
        return Q_HANDLED();
#else
        me->rowIdx = 0U;
        if (disp_start_next_dirty(me) != 0U)
        {
            return Q_TRAN(&Disp_drawing);
        }
        bsp_stat_oled(bsp_now_us() - me->t0Us);
        return Q_HANDLED();
#endif
    }
    case BUS_DONE_SIG:
        DG_INC(g_dg_disp_idle);
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState Disp_drawing(Display *const me, QEvt const *const e)
{
    switch (e->sig)
    {
    case OLED_SET_LOAD_SIG:
        me->loadOled = Q_EVT_CAST(SmallEvt)->b0;
        bsp_set_load_oled_meta(me->loadOled);
        return Q_HANDLED();
    case OLED_SNAP_SIG:
        DG_INC(g_dg_disp_snap);
        disp_unpack(Q_EVT_CAST(SmallEvt), &me->pending);
        me->hasPending = 1U;
        return Q_HANDLED();
    case BUS_DONE_SIG:
    {
        SmallEvt const *const d = Q_EVT_CAST(SmallEvt);
        DG_INC(g_dg_disp_done);
        if ((bus_status_t)(int8_t)d->b0 != BUS_OK)
        {
            /* Abort current frame cleanly on bus error */
            uint32_t t1 = bsp_now_us();
            bsp_stat_oled(t1 - me->t0Us);
            me->hasPending = 0U;
            return Q_TRAN(&Disp_idle);
        }
        if (me->chunkIdx < (128U / OLED_CHUNK_BYTES))
        {
            uint8_t off = (uint8_t)(me->chunkIdx * OLED_CHUNK_BYTES);
            me->chunkIdx++;
            BusReqEvt *req = Q_NEW(BusReqEvt, BUS_REQ_SIG);
            req->replyTo = &me->super;
            req->t0_us = bsp_now_us();
            req->op = BUS_OP_WRITE;
            req->addr7 = DISP_OLED_ADDR;
            req->reg = 0U;
            req->len = OLED_CHUNK_BYTES + 1U;
            req->tag = me->rowIdx;
            req->data[0] = 0x40U;
            memcpy(&req->data[1], &me->rowBuf[off], OLED_CHUNK_BYTES);
            DG_INC(g_dg_disp_post);
        QACTIVE_POST(AO_Bus, &req->super, &me->super);
            return Q_HANDLED();
        }
        me->valid[me->rowIdx] = 1U;
        me->rowIdx++;
        if (disp_start_next_dirty(me) != 0U)
        {
            return Q_HANDLED();
        }
        uint32_t t1 = bsp_now_us();
        bsp_stat_oled(t1 - me->t0Us);
        if ((t1 - me->t0Us) > 5000U)
        {
            bsp_evt_add(EVT_OLED_START, me->t0Us);
            bsp_evt_add(EVT_OLED_DONE, t1);
        }
        if (me->hasPending != 0U)
        {
            me->cur = me->pending;
            me->hasPending = 0U;
            me->t0Us = bsp_now_us();
            if (me->loadOled != 0U)
            {
                me->valid[3] = 0U;
            }
            me->rowIdx = 0U;
            if (disp_start_next_dirty(me) != 0U)
            {
                return Q_HANDLED();
            }
            bsp_stat_oled(bsp_now_us() - me->t0Us);
        }
        return Q_TRAN(&Disp_idle);
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}