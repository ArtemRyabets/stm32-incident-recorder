/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : Main program body
 ******************************************************************************
 * @attention
 *
 * Copyright (c) 2026 STMicroelectronics.
 * All rights reserved.
 *
 * This software is licensed under terms that can be found in the LICENSE file
 * in the root directory of this software component.
 * If no LICENSE file comes with this software, it is provided AS-IS.
 *
 ******************************************************************************
 */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "board_pins.h"
#include "platform_i2c.h"
#include "platform_io.h"
#include "mpu6050.h"
#include "ssd1306.h"
#include "ldr.h"
#include "recorder.h"
#include "cli.h"
#include "selftest.h"
#include "perf_stats.h"
#include "evt_log.h"
#include <stdio.h>
#include <string.h>
#include "platform_perf.h"
#include "platform_mem.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#ifndef FW_GIT_HASH
#define FW_GIT_HASH "unknown"
#endif
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;

I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
static i2c_bus_t g_i2c;
static adc_if_t g_adc;
static uart_io_t g_uart;
static mpu6050_t g_mpu;
static ssd1306_t g_oled;
static ldr_t g_ldr;
static Recorder g_rec;
static Cli g_cli;
/* ЛР3: вимірювання швидкодії (методичка, §5.1; задачі T1–T8 — docs/tasks.md) */
#define APP_TICK_PERIOD_MS_DEFAULT 200U                        /* період тіку T3..T8 (docs/tasks.md) */
static uint32_t g_tick_period_ms = APP_TICK_PERIOD_MS_DEFAULT; /* змінюється лише для пошуку точки зламу (§6.2) */
static uint32_t g_stats_reset_ms;                              /* момент останнього stats reset */
static uint32_t g_uart_rx_base;                                /* лічильники USART2 на момент stats reset */
static uint32_t g_uart_ore_base;
static uint32_t g_mpu_err;          /* невдалих читань MPU6050 з моменту stats reset */
static uint8_t g_fault_mpu;         /* 1 — інжекція відмови I2C увімкнена (§6.2) */
static uint8_t g_load_oled;         /* 1 — рядок LDR на OLED перемальовується щотіку (сценарій S3) */
static perf_stat_t g_st_cli;        /* T1+T2: cli_poll(), лише коли прийнято байти */
static perf_stat_t g_st_sensors;    /* T3: акселерометр + освітленість */
static perf_stat_t g_st_rec;        /* T4: rec_step() */
static perf_stat_t g_st_msg;        /* T6: повідомлення [ALERT]/[STATE] */
static perf_stat_t g_st_leds;       /* T7: світлодіоди */
static perf_stat_t g_st_oled;       /* T8: оновлення OLED */
static perf_stat_t g_st_tick;       /* увесь тік 200 мс (T3..T8) */
static perf_stat_t g_st_loop;       /* одна ітерація while (1) */
static perf_stat_t g_st_overhead;   /* вартість виміру: два виклики таймера поспіль */
static perf_period_t g_per_tick;    /* джитер тіку 200 мс */
static perf_load_t g_load;          /* завантаження CPU, вікно 1 с */
static perf_stat_t g_st_btn_accept; /* T5: фронт кнопки (EXTI) -> rec_step() прийняв натискання */
static perf_stat_t g_st_btn_led;    /* T5: фронт кнопки (EXTI) -> оновлено світлодіоди */
static uint32_t g_btn_accepted;     /* натискань прийнято */
static uint32_t g_btn_missed;       /* натискань, яких цикл не побачив */
static uint8_t g_btn_wait_led;      /* натискання прийнято, чекаємо оновлення світлодіодів */
static uint32_t g_btn_t_press;      /* момент фронту прийнятого натискання */
static evt_log_t g_evt;             /* журнал подій (методичка, §5.2) */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void app_on_selftest(void *ctx)
{
  (void)ctx;
  (void)selftest_run(&g_mpu, &g_oled, &g_ldr, &g_uart, NULL);
}

static void app_on_diag_nack(void *ctx)
{
  (void)ctx;
  (void)selftest_diag_nack(&g_i2c, &g_uart, BOARD_NACK_TEST_ADDR7);
}

static void app_perf_reset(void)
{
  perf_stat_init(&g_st_cli, "cli");
  perf_stat_init(&g_st_sensors, "sensors");
  perf_stat_init(&g_st_rec, "rec");
  perf_stat_init(&g_st_msg, "msg");
  perf_stat_init(&g_st_leds, "leds");
  perf_stat_init(&g_st_oled, "oled");
  perf_stat_init(&g_st_tick, "tick");
  perf_stat_init(&g_st_loop, "loop");
  perf_stat_init(&g_st_overhead, "perf_overhead");
  perf_stat_init(&g_st_btn_accept, "btn_accept");
  perf_stat_init(&g_st_btn_led, "btn_led");
  g_btn_accepted = 0U;
  g_btn_missed = 0U;
  perf_period_init(&g_per_tick, "tick", g_tick_period_ms * 1000U);
  g_stats_reset_ms = platform_tick_ms();
  g_uart_rx_base = platform_uart_rx_bytes();
  g_uart_ore_base = platform_uart_ore_count();
  g_mpu_err = 0U;
  perf_load_init(&g_load, 1000000U, platform_perf_now_us());

  /* Вартість самого виміру (методичка, §5): два виклики таймера поспіль */
  for (uint32_t i = 0U; i < 100U; i++)
  {
    uint32_t a = platform_perf_now_us();
    uint32_t b = platform_perf_now_us();
    perf_stat_add(&g_st_overhead, b - a);
  }
}

static void app_on_stats(void *ctx, uint8_t reset)
{
  (void)ctx;
  if (reset != 0U)
  {
    app_perf_reset();
    g_uart.write_str(g_uart.ctx, "OK: stats reset\r\n");
    return;
  }

  char line[112];
  /* Перший рядок — умови прогону: збірка, тривалість, період тіку, інжекція відмови (§5.2, §6.3) */
  snprintf(line, sizeof(line), "RUN fw=%s t_ms=%lu since_reset_ms=%lu period_ms=%lu fault_mpu=%u load_oled=%u\r\n",
           FW_GIT_HASH, (unsigned long)platform_tick_ms(),
           (unsigned long)(platform_tick_ms() - g_stats_reset_ms),
           (unsigned long)g_tick_period_ms, (unsigned)g_fault_mpu, (unsigned)g_load_oled);
  g_uart.write_str(g_uart.ctx, line);

  const perf_stat_t *stats[] = {
      &g_st_cli, &g_st_sensors, &g_st_rec, &g_st_msg, &g_st_leds,
      &g_st_oled, &g_st_tick, &g_st_loop, &g_st_overhead,
      &g_st_btn_accept, &g_st_btn_led};
  for (uint32_t i = 0U; i < (sizeof(stats) / sizeof(stats[0])); i++)
  {
    (void)perf_stat_format(stats[i], line, sizeof(line));
    g_uart.write_str(g_uart.ctx, line);
  }
  (void)perf_period_format(&g_per_tick, line, sizeof(line));
  g_uart.write_str(g_uart.ctx, line);
  /* Моменти крайніх значень джитера — для зіставлення із записом логічного аналізатора */
  snprintf(line, sizeof(line), "JITAT name=%s min_at_us=%lu max_at_us=%lu\r\n",
           g_per_tick.name, (unsigned long)g_per_tick.jit_min_at_us,
           (unsigned long)g_per_tick.jit_max_at_us);
  g_uart.write_str(g_uart.ctx, line);
  (void)perf_load_format(&g_load, line, sizeof(line));
  g_uart.write_str(g_uart.ctx, line);
  snprintf(line, sizeof(line), "PERF source=systick reads=%lu glitches=%lu glitch_max_us=%lu glitch_isr=%lu\r\n",
           (unsigned long)platform_perf_reads(),
           (unsigned long)platform_perf_glitches(),
           (unsigned long)platform_perf_glitch_max_us(),
           (unsigned long)platform_perf_glitch_isr());
  g_uart.write_str(g_uart.ctx, line);

  /* Діагностика часової бази: сирі значення перших збоїв, фаза обробника SysTick,
   * кількість читань у захисній зоні */
  {
    const perf_glitch_t *gl = NULL;
    uint32_t gn = platform_perf_glitch_log(&gl);
    for (uint32_t i = 0U; i < gn; i++)
    {
      snprintf(line, sizeof(line), "GLITCH i=%lu prev=%lu.%03lu now=%lu.%03lu back=%lu adj=%u isr=%u prev_isr=%u\r\n",
               (unsigned long)i,
               (unsigned long)gl[i].prev_ms, (unsigned long)gl[i].prev_sub,
               (unsigned long)gl[i].ms, (unsigned long)gl[i].sub,
               (unsigned long)gl[i].back,
               (unsigned)gl[i].adj, (unsigned)gl[i].isr, (unsigned)gl[i].prev_isr);
      g_uart.write_str(g_uart.ctx, line);
    }

    uint32_t pn = 0U;
    int32_t pmin = 0;
    int32_t pmax = 0;
    platform_perf_tick_phase(&pn, &pmin, &pmax);
    snprintf(line, sizeof(line), "TICKPHASE n=%lu min_us=%ld max_us=%ld\r\n",
             (unsigned long)pn, (long)pmin, (long)pmax);
    g_uart.write_str(g_uart.ctx, line);
    snprintf(line, sizeof(line), "GUARD zone_us=20 hits=%lu\r\n",
             (unsigned long)platform_perf_guard_hits());
    g_uart.write_str(g_uart.ctx, line);
  }

  snprintf(line, sizeof(line), "UART rx_bytes=%lu ore=%lu\r\n",
           (unsigned long)(platform_uart_rx_bytes() - g_uart_rx_base),
           (unsigned long)(platform_uart_ore_count() - g_uart_ore_base));
  g_uart.write_str(g_uart.ctx, line);
  snprintf(line, sizeof(line), "I2C mpu_err=%lu\r\n", (unsigned long)g_mpu_err);
  g_uart.write_str(g_uart.ctx, line);
  snprintf(line, sizeof(line), "BTN edges=%lu accepted=%lu missed=%lu\r\n",
           (unsigned long)platform_btn_irq_edges(), (unsigned long)g_btn_accepted,
           (unsigned long)g_btn_missed);
  g_uart.write_str(g_uart.ctx, line);
}

static uint8_t app_parse_u32(const char *s, uint32_t *out)
{
  uint32_t val = 0U;
  if (s == NULL || *s < '0' || *s > '9')
  {
    return 0U;
  }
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

static uint8_t app_on_command(void *ctx, const char *cmd)
{
  (void)ctx;
  if (strncmp(cmd, "set period ", 11U) == 0)
  {
    /* ЛР3, §6.2 «пошук точки зламу»: зміна періоду тіку T3..T8 */
    uint32_t ms = 0U;
    if (app_parse_u32(&cmd[11], &ms) != 0U && ms >= 10U && ms <= 2000U)
    {
      g_tick_period_ms = ms;
      perf_period_init(&g_per_tick, "tick", ms * 1000U);
      char line[48];
      snprintf(line, sizeof(line), "OK: period_ms=%lu\r\n", (unsigned long)ms);
      g_uart.write_str(g_uart.ctx, line);
    }
    else
    {
      g_uart.write_str(g_uart.ctx, "ERR: expected 10..2000\r\n");
    }
    return 1U;
  }
  if (strcmp(cmd, "fault mpu on") == 0 || strcmp(cmd, "fault mpu off") == 0)
  {
    /* ЛР3, §6.2 «відмова пристрою»: читання MPU6050 спрямовується на вільну адресу 0x69,
     * шина відповідає NACK. Зависання шини (timeout 100 мс) у Wokwi відтворити неможливо. */
    g_fault_mpu = (cmd[11] == 'n') ? 1U : 0U;
    g_mpu.addr7 = (g_fault_mpu != 0U) ? BOARD_NACK_TEST_ADDR7 : BOARD_MPU6050_ADDR7;
    g_uart.write_str(g_uart.ctx, (g_fault_mpu != 0U) ? "OK: fault mpu ON\r\n" : "OK: fault mpu OFF\r\n");
    return 1U;
  }
  if (strcmp(cmd, "load oled on") == 0 || strcmp(cmd, "load oled off") == 0)
  {
    /* ЛР3, сценарій S3 (docs/tasks.md, H3): довга операція в кожному тіку — рядок LDR
     * на OLED перемальовується щотіку (~97 мс), як за шумного датчика освітленості. */
    g_load_oled = (cmd[11] == 'n') ? 1U : 0U;
    g_uart.write_str(g_uart.ctx, (g_load_oled != 0U) ? "OK: load oled ON\r\n" : "OK: load oled OFF\r\n");
    return 1U;
  }
  if (strcmp(cmd, "evt") == 0)
  {
    evt_log_dump(&g_evt, &g_uart, FW_GIT_HASH);
    return 1U;
  }
  if (strcmp(cmd, "mem") == 0)
  {
    /* ЛР3, §5.4: виміряна глибина стека (stack painting) і межа heap */
    char line[112];
    snprintf(line, sizeof(line), "MEM stack_used=%lu stack_reserved=%lu heap_used=%lu heap_reserved=%lu\r\n",
             (unsigned long)platform_stack_used_bytes(),
             (unsigned long)platform_stack_reserved_bytes(),
             (unsigned long)platform_heap_used_bytes(),
             (unsigned long)platform_heap_reserved_bytes());
    g_uart.write_str(g_uart.ctx, line);
    return 1U;
  }
  if (strcmp(cmd, "evt clear") == 0)
  {
    evt_log_init(&g_evt);
    g_uart.write_str(g_uart.ctx, "OK: event log cleared\r\n");
    return 1U;
  }
  return 0U;
}

static void app_render_oled(const Recorder *r, uint16_t ldr_raw)
{
  char line[SSD1306_MAX_COLS + 1U];
  (void)ssd1306_draw_line(&g_oled, 0U, "INCIDENT RECORDER");
  snprintf(line, sizeof(line), "ST:%-8s EV:%u", rec_state_str(r->state), (unsigned int)r->total_events);
  (void)ssd1306_draw_line(&g_oled, 2U, line);

  const RecEvent *last = rec_get_last_event(r);
  if (last != NULL)
  {
    snprintf(line, sizeof(line), "LAST:%-5s #%u", rec_trigger_str(last->trigger), (unsigned int)last->id);
  }
  else
  {
    snprintf(line, sizeof(line), "LAST:NONE");
  }
  (void)ssd1306_draw_line(&g_oled, 4U, line);

  snprintf(line, sizeof(line), "LDR:%-4u dA:%lu", (unsigned int)ldr_raw, (unsigned long)r->last_delta_acc);
  (void)ssd1306_draw_line(&g_oled, 6U, line);
}
/* USER CODE END 0 */

/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void)
{

  /* USER CODE BEGIN 1 */
  platform_stack_paint(); /* ЛР3, §5.4: фарбування стека — до будь-яких інших викликів */
  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART2_UART_Init();
  MX_ADC1_Init();
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  platform_perf_init();
  platform_io_init();
  platform_btn_irq_init();
  evt_log_init(&g_evt);
  platform_i2c_bind(&g_i2c, &hi2c1);
  platform_adc_bind(&g_adc, &hadc1);
  platform_uart_bind(&g_uart, &huart2);

  uint8_t mpu_id = 0U;
  (void)mpu6050_init(&g_mpu, &g_i2c, BOARD_MPU6050_ADDR7, &mpu_id);
  (void)ssd1306_init(&g_oled, &g_i2c, BOARD_SSD1306_ADDR7);
  (void)ldr_init(&g_ldr, &g_adc, LDR_DEFAULT_VREF_MV);

  g_uart.write_str(g_uart.ctx, "\r\n=== STM32 Incident Recorder (v3.0 superloop) FW git=" FW_GIT_HASH " ===\r\n");
  (void)selftest_run(&g_mpu, &g_oled, &g_ldr, &g_uart, NULL);

  rec_init(&g_rec);
  CliCallbacks cbs = {NULL, app_on_selftest, app_on_diag_nack, app_on_stats, app_on_command};
  cli_init(&g_cli, &g_uart, &cbs);

  mpu6050_raw_t acc = {0, 0, 0};
  uint16_t ldr_val = 0U;
  (void)mpu6050_read_accel_raw(&g_mpu, &acc);
  (void)ldr_read_raw(&g_ldr, &ldr_val);
  app_render_oled(&g_rec, ldr_val);

  char boot_msg[96];
  snprintf(boot_msg, sizeof(boot_msg),
           "[BOOT] MPU=0x%02X | State=%s | Type 'help' or press BTN\r\n",
           (unsigned int)mpu_id, rec_state_str(g_rec.state));
  g_uart.write_str(g_uart.ctx, boot_msg);

  app_perf_reset();
  uint32_t last_sample_ms = 0U;
  uint8_t blink = 0U;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    uint32_t t_loop = platform_perf_now_us();
    uint32_t now_ms = platform_tick_ms();

    /* T1/T2: прийом байтів і команди CLI (у статистику — лише якщо були байти).
     * Початок збігається з початком ітерації: окреме читання часу не потрібне. */
    uint32_t t0 = t_loop;
    uint32_t rx = cli_poll(&g_cli, &g_rec, now_ms, acc.ax, acc.ay, acc.az, ldr_val);
    if (rx != 0U)
    {
      uint32_t dt = platform_perf_now_us() - t0;
      perf_stat_add(&g_st_cli, dt);
      perf_load_add_busy(&g_load, dt);
    }

    if ((now_ms - last_sample_ms) >= g_tick_period_ms)
    {
      last_sample_ms = now_ms;
      platform_probe_tick_on(); /* службовий пін: початок тіку (методичка, §5.3) */
      uint32_t t_tick = platform_perf_now_us();
      perf_period_mark(&g_per_tick, t_tick);

      /* T3: датчики */
      t0 = t_tick;
      if (mpu6050_read_accel_raw(&g_mpu, &acc) != BUS_OK)
      {
        g_mpu_err++; /* попереднє значення acc лишається */
      }
      (void)ldr_read_raw(&g_ldr, &ldr_val);
      uint32_t t1 = platform_perf_now_us();
      perf_stat_add(&g_st_sensors, t1 - t0);

      /* T4 (+T5 кнопка): автомат станів, детекція, журнал */
      RecState prev_state = g_rec.state;
      uint8_t new_ev = rec_step(&g_rec, now_ms, acc.ax, acc.ay, acc.az, ldr_val, platform_btn_read());
      t0 = platform_perf_now_us();
      perf_stat_add(&g_st_rec, t0 - t1);

      /* T5: затримка реакції на кнопку (момент фронту — з EXTI) */
      uint32_t t_press = 0U;
      uint8_t released = 0U;
      if (platform_btn_irq_peek(&t_press, &released) != 0U)
      {
        if (g_rec.btn_last_ms == now_ms) /* rec_step() прийняв натискання в цьому тіку */
        {
          perf_stat_add(&g_st_btn_accept, t0 - t_press);
          evt_log_add(&g_evt, EVT_BTN_PRESS, t_press);
          evt_log_add(&g_evt, EVT_BTN_ACCEPT, t0);
          g_btn_accepted++;
          g_btn_wait_led = 1U;
          g_btn_t_press = t_press;
          platform_btn_irq_clear();
        }
        else if (released != 0U) /* відпущено до того, як цикл його побачив */
        {
          evt_log_add(&g_evt, EVT_BTN_PRESS, t_press);
          evt_log_add(&g_evt, EVT_BTN_MISSED, t0);
          g_btn_missed++;
          platform_btn_irq_clear();
        }
      }
      if (new_ev != 0U)
      {
        evt_log_add(&g_evt, EVT_ALERT, t0);
      }

      /* T6: повідомлення */
      uint8_t sent = 0U;
      if (new_ev != 0U)
      {
        const RecEvent *ev = rec_get_last_event(&g_rec);
        char msg[112];
        snprintf(msg, sizeof(msg),
                 "[ALERT #%u] t=%lu ms | TRIG=%s | dACC=%lu | LDR=%u\r\n",
                 (unsigned int)ev->id, (unsigned long)ev->uptime_ms,
                 rec_trigger_str(ev->trigger), (unsigned long)ev->delta_acc,
                 (unsigned int)ev->ldr);
        g_uart.write_str(g_uart.ctx, msg);
        sent = 1U;
      }
      else if (g_rec.state != prev_state)
      {
        char msg[80];
        snprintf(msg, sizeof(msg), "[STATE] %s -> %s\r\n",
                 rec_state_str(prev_state), rec_state_str(g_rec.state));
        g_uart.write_str(g_uart.ctx, msg);
        sent = 1U;
      }
      t1 = platform_perf_now_us();
      if (sent != 0U)
      {
        perf_stat_add(&g_st_msg, t1 - t0);
      }

      /* T7: світлодіоди */
      blink ^= 1U;
      uint8_t arm_led = (g_rec.state == REC_STATE_ARMED || g_rec.state == REC_STATE_ALERT) ? 1U : 0U;
      uint8_t alert_led = (g_rec.state == REC_STATE_ALERT && blink != 0U) ? 1U : 0U;
      platform_leds_set(arm_led, alert_led);
      t0 = platform_perf_now_us();
      perf_stat_add(&g_st_leds, t0 - t1);
      if (g_btn_wait_led != 0U)
      {
        perf_stat_add(&g_st_btn_led, t0 - g_btn_t_press);
        evt_log_add(&g_evt, EVT_LED_UPDATE, t0);
        g_btn_wait_led = 0U;
      }
      /* T8: OLED */
      if (g_load_oled != 0U)
      {
        g_oled.cache_valid[6] = 0U; /* S3: рядок LDR вважається зміненим — перемалювати */
      }
      app_render_oled(&g_rec, ldr_val);
      t1 = platform_perf_now_us();
      platform_probe_tick_off(); /* службовий пін: кінець тіку */
      perf_stat_add(&g_st_oled, t1 - t0);
      if ((t1 - t0) > 5000U)
      {
        evt_log_add(&g_evt, EVT_OLED_START, t0);
        evt_log_add(&g_evt, EVT_OLED_DONE, t1);
      }

      uint32_t dt_tick = t1 - t_tick;
      perf_stat_add(&g_st_tick, dt_tick);
      perf_load_add_busy(&g_load, dt_tick);
    }

    /* Одне читання часу на кінець ітерації — і для завантаження, і для тривалості циклу */
    uint32_t t_end = platform_perf_now_us();
    (void)perf_load_update(&g_load, t_end);
    perf_stat_add(&g_st_loop, t_end - t_loop);
  }
  /* USER CODE END 3 */
}

/**
 * @brief System Clock Configuration
 * @retval None
 */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_FLASH_SET_LATENCY(FLASH_LATENCY_1);

  /** Initializes the RCC Oscillators according to the specified parameters
   * in the RCC_OscInitTypeDef structure.
   */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSIDiv = RCC_HSI_DIV1;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
   */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_1) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
 * @brief ADC1 Initialization Function
 * @param None
 * @retval None
 */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
   */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.ScanConvMode = ADC_SCAN_SEQ_FIXED;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.LowPowerAutoPowerOff = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  hadc1.Init.DMAContinuousRequests = DISABLE;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc1.Init.SamplingTimeCommon1 = ADC_SAMPLETIME_1CYCLE_5;
  hadc1.Init.OversamplingMode = DISABLE;
  hadc1.Init.TriggerFrequencyMode = ADC_TRIGGER_FREQ_HIGH;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
   */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = ADC_RANK_CHANNEL_NUMBER;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */
}

/**
 * @brief I2C1 Initialization Function
 * @param None
 * @retval None
 */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x10805D88;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
   */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
   */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */
}

/**
 * @brief USART2 Initialization Function
 * @param None
 * @retval None
 */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  huart2.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart2.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart2.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */
}

/**
 * @brief GPIO Initialization Function
 * @param None
 * @retval None
 */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LED_ARM_Pin | LED_ALERT_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : LED_ARM_Pin LED_ALERT_Pin */
  GPIO_InitStruct.Pin = LED_ARM_Pin | LED_ALERT_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : BTN_ACTION_Pin */
  GPIO_InitStruct.Pin = BTN_ACTION_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(BTN_ACTION_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
 * @brief  This function is executed in case of error occurrence.
 * @retval None
 */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
 * @brief  Reports the name of the source file and the source line number
 *         where the assert_param error has occurred.
 * @param  file: pointer to the source file name
 * @param  line: assert_param error line source number
 * @retval None
 */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */