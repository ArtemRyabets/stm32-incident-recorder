#include "cli.h"
#include <stdio.h>
#include <string.h>

static void cli_write(const Cli *c, const char *s)
{
  if (c != NULL && c->io != NULL && c->io->write_str != NULL && s != NULL)
  {
    c->io->write_str(c->io->ctx, s);
  }
}

static void cli_lock(const Cli *c, uint8_t take)
{
  if (c->cb.lock != NULL)
  {
    c->cb.lock(c->cb.ctx, take);
  }
}

static uint8_t cli_uses_recorder(const char *cmd)
{
  return (strcmp(cmd, "status") == 0 || strcmp(cmd, "arm") == 0 ||
          strcmp(cmd, "disarm") == 0 || strcmp(cmd, "ack") == 0 ||
          strcmp(cmd, "log") == 0 || strcmp(cmd, "clear") == 0 ||
          strncmp(cmd, "set shock ", 10U) == 0 ||
          strncmp(cmd, "set light ", 10U) == 0) ? 1U : 0U;
}

static uint8_t parse_u32(const char *s, uint32_t *out)
{
  if (s == NULL || *s < '0' || *s > '9')
  {
    return 0U;
  }
  uint32_t val = 0U;
  while (*s >= '0' && *s <= '9')
  {
    val = val * 10U + (uint32_t)(*s - '0');
    s++;
  }
  if (*s != '\0')
  {
    return 0U;
  }
  *out = val;
  return 1U;
}

static void cli_print_help(const Cli *c)
{
  cli_write(c,
            "Commands:\r\n"
            "  help            - show commands\r\n"
            "  status          - state, thresholds, sensors\r\n"
            "  selftest        - run hardware self-test\r\n"
            "  diag nack       - trigger intentional I2C NACK on 0x69\r\n"
            "  stats           - timing statistics (STAT/JIT/LOAD)\r\n"
            "  stats reset     - reset timing statistics\r\n"
            "  evt / evt clear - dump / clear event log (EVT t_us=...)\r\n"
            "  mem             - measured stack depth (stack painting)\r\n"
            "  arm / disarm    - toggle guard mode\r\n"
            "  ack             - acknowledge alert & re-arm\r\n"
            "  log             - dump incident ring buffer\r\n"
            "  clear           - clear incident log\r\n"
            "  set shock <n>   - set shock threshold (500..50000)\r\n"
            "  set light <n>   - set light threshold (50..4000)\r\n"
            "  set period <ms> - tick period for load tests (10..2000, default 200)\r\n"
            "  fault mpu on|off - inject I2C fault (MPU6050 read -> 0x69, NACK)\r\n"
            "  load oled on|off - redraw OLED LDR line every tick (scenario S3)\r\n"
            "  tasks / heap / trace on|off - RTOS stats\r\n"
            "  os lock mutex|sem|hog <ms>|ctxsw|stackovf\r\n");
}

static void cli_print_log(const Cli *c, const Recorder *r)
{
  char out[128];
  if (r->log_count == 0U)
  {
    cli_write(c, "Log is empty.\r\n");
    return;
  }

  snprintf(out, sizeof(out), "=== Incident Log (%u stored / %u total) ===\r\n",
           (unsigned int)r->log_count, (unsigned int)r->total_events);
  cli_write(c, out);

  uint8_t start = (uint8_t)((r->log_head + REC_LOG_CAPACITY - r->log_count) % REC_LOG_CAPACITY);
  for (uint8_t i = 0U; i < r->log_count; i++)
  {
    const RecEvent *ev = &r->log[(start + i) % REC_LOG_CAPACITY];
    snprintf(out, sizeof(out), "  #%u | t=%lu ms | TRIG=%-5s | dACC=%lu | LDR=%u\r\n",
             (unsigned int)ev->id, (unsigned long)ev->uptime_ms,
             rec_trigger_str(ev->trigger), (unsigned long)ev->delta_acc,
             (unsigned int)ev->ldr);
    cli_write(c, out);
  }
}

static void cli_exec(Cli *c, Recorder *r, uint32_t now_ms,
                     int16_t ax, int16_t ay, int16_t az, uint16_t ldr)
{
  char out[192];

  while (c->len > 0U && c->buf[c->len - 1U] == ' ')
  {
    c->len--;
  }
  c->buf[c->len] = '\0';

  if (c->len == 0U)
  {
    return;
  }

  for (uint8_t i = 0U; i < c->len; i++)
  {
    if (c->buf[i] >= 'A' && c->buf[i] <= 'Z')
    {
      c->buf[i] = (char)(c->buf[i] + ('a' - 'A'));
    }
  }

  uint8_t locked = cli_uses_recorder(c->buf);
  if (locked != 0U)
  {
    cli_lock(c, 1U);
  }

  if (strcmp(c->buf, "help") == 0)
  {
    cli_print_help(c);
  }
  else if (strcmp(c->buf, "status") == 0)
  {
    snprintf(out, sizeof(out),
             "State=%s | Events=%u | t=%lu ms\r\n"
             "Sensors: ACC=(%d,%d,%d) dACC=%lu | LDR=%u (base=%u)\r\n"
             "Thresholds: shock=%lu | light=%u\r\n",
             rec_state_str(r->state), (unsigned int)r->total_events,
             (unsigned long)now_ms,
             (int)ax, (int)ay, (int)az, (unsigned long)r->last_delta_acc,
             (unsigned int)ldr, (unsigned int)r->base_ldr,
             (unsigned long)r->shock_thresh, (unsigned int)r->light_thresh);
    cli_write(c, out);
  }
  else if (strcmp(c->buf, "selftest") == 0)
  {
    if (c->cb.on_selftest != NULL)
    {
      c->cb.on_selftest(c->cb.ctx);
    }
  }
  else if (strcmp(c->buf, "diag nack") == 0)
  {
    if (c->cb.on_diag_nack != NULL)
    {
      c->cb.on_diag_nack(c->cb.ctx);
    }
  }
  else if (strcmp(c->buf, "stats") == 0 || strcmp(c->buf, "stats reset") == 0)
  {
    if (c->cb.on_stats != NULL)
    {
      c->cb.on_stats(c->cb.ctx, (c->buf[5] == ' ') ? 1U : 0U);
    }
  }
  else if (strcmp(c->buf, "arm") == 0)
  {
    rec_arm(r, ax, ay, az, ldr);
    snprintf(out, sizeof(out), "OK: ARMED (base LDR=%u, ACC=(%d,%d,%d))\r\n",
             (unsigned int)ldr, (int)ax, (int)ay, (int)az);
    cli_write(c, out);
  }
  else if (strcmp(c->buf, "disarm") == 0)
  {
    rec_disarm(r);
    cli_write(c, "OK: DISARMED\r\n");
  }
  else if (strcmp(c->buf, "ack") == 0)
  {
    if (r->state == REC_STATE_ALERT)
    {
      rec_ack(r, ax, ay, az, ldr);
      cli_write(c, "OK: ALERT acknowledged -> ARMED\r\n");
    }
    else
    {
      cli_write(c, "No active ALERT.\r\n");
    }
  }
  else if (strcmp(c->buf, "log") == 0)
  {
    cli_print_log(c, r);
  }
  else if (strcmp(c->buf, "clear") == 0)
  {
    rec_clear_log(r);
    cli_write(c, "OK: Log cleared.\r\n");
  }
  else if (strncmp(c->buf, "set shock ", 10U) == 0)
  {
    uint32_t val = 0U;
    if (parse_u32(&c->buf[10], &val) && val >= 500U && val <= 50000U)
    {
      r->shock_thresh = val;
      snprintf(out, sizeof(out), "OK: shock_thresh=%lu\r\n", (unsigned long)val);
      cli_write(c, out);
    }
    else
    {
      cli_write(c, "ERR: expected 500..50000\r\n");
    }
  }
  else if (strncmp(c->buf, "set light ", 10U) == 0)
  {
    uint32_t val = 0U;
    if (parse_u32(&c->buf[10], &val) && val >= 50U && val <= 4000U)
    {
      r->light_thresh = (uint16_t)val;
      snprintf(out, sizeof(out), "OK: light_thresh=%u\r\n", (unsigned int)val);
      cli_write(c, out);
    }
    else
    {
      cli_write(c, "ERR: expected 50..4000\r\n");
    }
  }
  else if (c->cb.on_command == NULL || c->cb.on_command(c->cb.ctx, c->buf) == 0U)
  {
    cli_write(c, "Unknown command. Type 'help'.\r\n");
  }

  if (locked != 0U)
  {
    cli_lock(c, 0U);
  }
}

void cli_init(Cli *c, const uart_io_t *io, const CliCallbacks *cb)
{
  if (c == NULL)
  {
    return;
  }
  memset(c, 0, sizeof(*c));
  c->io = io;
  if (cb != NULL)
  {
    c->cb = *cb;
  }
}

uint32_t cli_poll(Cli *c, Recorder *rec, uint32_t now_ms,
                  int16_t ax, int16_t ay, int16_t az, uint16_t ldr)
{
  if (c == NULL || c->io == NULL || c->io->read_byte == NULL || rec == NULL)
  {
    return 0U;
  }

  uint32_t rx_count = 0U;
  uint8_t ch = 0U;
  while (c->io->read_byte(c->io->ctx, &ch) != 0)
  {
    rx_count++;
    if (ch == '\r' || ch == '\n')
    {
      if (c->len > 0U)
      {
        cli_write(c, "\r\n");
        cli_exec(c, rec, now_ms, ax, ay, az, ldr);
        c->len = 0U;
      }
    }
    else if (ch == '\b' || ch == 0x7FU)
    {
      if (c->len > 0U)
      {
        c->len--;
        cli_write(c, "\b \b");
      }
    }
    else if (ch >= 0x20U && ch <= 0x7EU)
    {
      if (c->len < (CLI_BUF_SIZE - 1U))
      {
        char echo[2] = {(char)ch, '\0'};
        c->buf[c->len++] = (char)ch;
        cli_write(c, echo);
      }
    }
  }
  return rx_count;
}