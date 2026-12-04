#include "evt_log.h"
#include <stdio.h>
#include <stddef.h>

void evt_log_init(evt_log_t *l)
{
  if (l == NULL)
  {
    return;
  }
  l->head = 0U;
  l->count = 0U;
  l->dropped = 0U;
}

void evt_log_add(evt_log_t *l, evt_id_t id, uint32_t t_us)
{
  if (l == NULL || id >= EVT_COUNT)
  {
    return;
  }
  l->buf[l->head].t_us = t_us;
  l->buf[l->head].id = (uint8_t)id;
  l->head = (l->head + 1U) % EVT_LOG_SIZE;
  if (l->count < EVT_LOG_SIZE)
  {
    l->count++;
  }
  else
  {
    l->dropped++;
  }
}

const char *evt_name(evt_id_t id)
{
  switch (id)
  {
    case EVT_BTN_PRESS:  return "btn_press";
    case EVT_BTN_ACCEPT: return "btn_accept";
    case EVT_BTN_MISSED: return "btn_missed";
    case EVT_LED_UPDATE: return "led_update";
    case EVT_ALERT:      return "alert";
    case EVT_OLED_START: return "oled_start";
    case EVT_OLED_DONE:  return "oled_done";
    default:             return "unknown";
  }
}

void evt_log_dump(const evt_log_t *l, const uart_io_t *io, const char *fw_version)
{
  if (l == NULL || io == NULL || io->write_str == NULL)
  {
    return;
  }
  char line[64];
  snprintf(line, sizeof(line), "EVTLOG fw=%s n=%lu dropped=%lu\r\n",
           (fw_version != NULL) ? fw_version : "unknown",
           (unsigned long)l->count, (unsigned long)l->dropped);
  io->write_str(io->ctx, line);

  uint32_t start = (l->head + EVT_LOG_SIZE - l->count) % EVT_LOG_SIZE;
  for (uint32_t i = 0U; i < l->count; i++)
  {
    const evt_rec_t *r = &l->buf[(start + i) % EVT_LOG_SIZE];
    snprintf(line, sizeof(line), "EVT t_us=%lu name=%s\r\n",
             (unsigned long)r->t_us, evt_name((evt_id_t)r->id));
    io->write_str(io->ctx, line);
  }
}