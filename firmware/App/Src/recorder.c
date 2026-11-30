#include "recorder.h"
#include <string.h>

static uint32_t abs_diff_i32(int32_t a, int32_t b)
{
  int32_t d = a - b;
  return (uint32_t)(d < 0 ? -d : d);
}

void rec_init(Recorder *r)
{
  memset(r, 0, sizeof(*r));
  r->state = REC_STATE_DISARMED;
  r->shock_thresh = 4000U;
  r->light_thresh = 300U;
}

void rec_arm(Recorder *r, int16_t ax, int16_t ay, int16_t az, uint16_t ldr)
{
  r->base_ax = ax;
  r->base_ay = ay;
  r->base_az = az;
  r->base_ldr = ldr;
  r->state = REC_STATE_ARMED;
}

void rec_disarm(Recorder *r)
{
  r->state = REC_STATE_DISARMED;
}

void rec_ack(Recorder *r, int16_t ax, int16_t ay, int16_t az, uint16_t ldr)
{
  if (r->state == REC_STATE_ALERT)
  {
    rec_arm(r, ax, ay, az, ldr);
  }
}

void rec_clear_log(Recorder *r)
{
  r->log_head = 0U;
  r->log_count = 0U;
  r->total_events = 0U;
}

static void rec_push_event(Recorder *r, uint32_t now_ms, RecTrigger trig,
                           uint32_t delta_acc, uint16_t ldr)
{
  r->total_events++;
  RecEvent *ev = &r->log[r->log_head];
  ev->id = r->total_events;
  ev->uptime_ms = now_ms;
  ev->trigger = trig;
  ev->delta_acc = delta_acc;
  ev->ldr = ldr;

  r->log_head = (uint8_t)((r->log_head + 1U) % REC_LOG_CAPACITY);
  if (r->log_count < REC_LOG_CAPACITY)
  {
    r->log_count++;
  }
}

uint8_t rec_step(Recorder *r, uint32_t now_ms,
                 int16_t ax, int16_t ay, int16_t az,
                 uint16_t ldr, uint8_t btn_pressed)
{
  uint8_t new_incident = 0U;

  /* Обработка фронта нажатия кнопки с антидребезгом 250 мс */
  if (btn_pressed && !r->btn_prev && (now_ms - r->btn_last_ms) >= 250U)
  {
    r->btn_last_ms = now_ms;
    if (r->state == REC_STATE_DISARMED)
    {
      rec_arm(r, ax, ay, az, ldr);
    }
    else if (r->state == REC_STATE_ARMED)
    {
      rec_disarm(r);
    }
    else
    {
      rec_ack(r, ax, ay, az, ldr);
    }
  }
  r->btn_prev = btn_pressed;

  uint32_t d_acc = abs_diff_i32(ax, r->base_ax)
                 + abs_diff_i32(ay, r->base_ay)
                 + abs_diff_i32(az, r->base_az);
  uint32_t d_ldr = abs_diff_i32(ldr, r->base_ldr);

  r->last_delta_acc = d_acc;
  r->last_ldr = ldr;

  if (r->state == REC_STATE_ARMED)
  {
    uint8_t trig = 0U;
    if (d_acc >= r->shock_thresh)
    {
      trig |= (uint8_t)REC_TRIG_SHOCK;
    }
    if (d_ldr >= r->light_thresh)
    {
      trig |= (uint8_t)REC_TRIG_LIGHT;
    }

    if (trig != 0U)
    {
      r->state = REC_STATE_ALERT;
      rec_push_event(r, now_ms, (RecTrigger)trig, d_acc, ldr);
      new_incident = 1U;
    }
  }

  return new_incident;
}

const char *rec_state_str(RecState st)
{
  switch (st)
  {
    case REC_STATE_ARMED:  return "ARMED";
    case REC_STATE_ALERT:  return "ALERT";
    default:               return "DISARMED";
  }
}

const char *rec_trigger_str(RecTrigger tr)
{
  switch (tr)
  {
    case REC_TRIG_SHOCK: return "SHOCK";
    case REC_TRIG_LIGHT: return "LIGHT";
    case REC_TRIG_BOTH:  return "BOTH";
    default:             return "NONE";
  }
}

const RecEvent *rec_get_last_event(const Recorder *r)
{
  if (r->log_count == 0U)
  {
    return (const RecEvent *)0;
  }
  uint8_t idx = (uint8_t)((r->log_head + REC_LOG_CAPACITY - 1U) % REC_LOG_CAPACITY);
  return &r->log[idx];
}