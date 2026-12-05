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
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* Подія для задачі app (черга g_q_app): натискання кнопки або нова вибірка датчиків */
typedef enum
{
  APP_EV_BTN = 0,
  APP_EV_SAMPLE = 1
} app_ev_type_t;

typedef struct
{
  uint8_t type;
  uint32_t t_us;  /* BTN: мітка EXTI; SAMPLE: момент вибірки */
  int16_t ax, ay, az;
  uint16_t ldr;
} app_ev_t;

/* Знімок стану для задачі oled (копія, без спільних змінних) */
typedef struct
{
  uint8_t state;
  uint16_t total_events;
  uint8_t has_last;
  uint8_t last_trig;
  uint16_t last_id;
  uint16_t ldr;
  uint32_t delta_acc;
} oled_snap_t;

typedef struct
{
  uint32_t t_us;
  const char *name;
} trace_rec_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#ifndef FW_GIT_HASH
#define FW_GIT_HASH "unknown"
#endif

/* Пріоритети задач (обґрунтування — docs/rtos-design.md) */
#define PRIO_PROBE 5U  /* вимір перемикання контексту (os ctxsw) */
#define PRIO_APP 4U    /* реакція на кнопку, автомат станів, світлодіоди */
#define PRIO_SENSOR 3U /* опитування MPU6050 і LDR з періодом 200 мс */
#define PRIO_CLI 2U    /* командний інтерфейс */
#define PRIO_HOG 2U    /* навантаження для сценаріїв 7.2 (os hog) */
#define PRIO_OLED 1U   /* довга операція: перемальовування OLED */

/* Розміри стеків, слова (4 Б); підібрано за uxTaskGetStackHighWaterMark (команда tasks) */
#define STK_APP 192U
#define STK_SENSOR 192U
#define STK_CLI 384U
#define STK_OLED 192U
#define STK_PROBE 64U
#define STK_HOG 64U
#define STK_OVF 64U /* навмисно замалий стек для сценарію os stackovf */

#define Q_APP_LEN 8U
#define UART_RX_Q_LEN 64U

#define I2C_LOCK_TIMEOUT_MS 300U
#define OLED_CHUNK 16U /* байтів даних OLED в одній транзакції I2C */
#define FAULT_ERR_LIMIT 5U /* невдалих читань MPU6050 поспіль до повідомлення [FAULT] (1 с) */
#define TRACE_SIZE 64U
#define MAX_TASKS 7U /* app, sensor, cli, oled, probe, hog, IDLE */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;

I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
static i2c_bus_t g_i2c_raw;  /* платформна шина без блокування */
static i2c_bus_t g_i2c;      /* шина MPU6050 і selftest: кожна транзакція під замком */
static i2c_bus_t g_i2c_oled; /* шина OLED: великі записи розбиті на шматки OLED_CHUNK */
static adc_if_t g_adc;
static uart_io_t g_uart;
static mpu6050_t g_mpu;
static ssd1306_t g_oled;
static ldr_t g_ldr;
static Recorder g_rec; /* власник — задача app; cli — лише під g_mtx_rec */
static Cli g_cli;

/* Об'єкти ядра */
static TaskHandle_t g_h_app, g_h_sensor, g_h_cli, g_h_oled, g_h_probe, g_h_hog;
static QueueHandle_t g_q_app;  /* ISR кнопки і sensor -> app */
static QueueHandle_t g_q_oled; /* app -> oled, довжина 1 (xQueueOverwrite) */
static SemaphoreHandle_t g_mtx_rec;  /* Recorder: app <-> cli */
static SemaphoreHandle_t g_mtx_i2c;  /* шина I2C1: м'ютекс (успадкування пріоритету) */
static SemaphoreHandle_t g_sem_i2c;  /* шина I2C1: двійковий семафор (сценарій інверсії) */
static volatile uint8_t g_lock_is_sem; /* 0 — м'ютекс, 1 — семафор (os lock) */
static volatile TaskHandle_t g_i2c_owner; /* діагностика: хто зараз тримає замок шини */
static volatile uint8_t g_oled_stage;     /* діагностика: 0 — чекає знімок, 1 — малює */

/* Стан, спільний між задачами лише через копії */
static app_ev_t g_last;          /* остання вибірка (під g_mtx_rec) */
static volatile uint32_t g_tick_period_ms = 200U;
static volatile uint8_t g_fault_mpu;
static volatile uint8_t g_load_oled;
static volatile uint32_t g_hog_ms;
static uint32_t g_stats_reset_ms;
static uint32_t g_uart_rx_base;
static uint32_t g_uart_ore_base;
static uint32_t g_rx_drop_base;
static volatile uint32_t g_mpu_err;
static volatile uint32_t g_q_app_drop;   /* події, що не вмістились у чергу app */
static volatile uint32_t g_i2c_lock_fail;

/* Вимірювання (формат ЛР3 + метрики ОС) */
static perf_stat_t g_st_cli, g_st_sensors, g_st_rec, g_st_msg, g_st_leds, g_st_oled;
static perf_stat_t g_st_tick;     /* ЛР4: цикл задачі sensor (від пробудження до віддачі вибірки) */
static perf_stat_t g_st_loop;     /* у FreeRTOS головного циклу немає: n = 0 */
static perf_stat_t g_st_overhead;
static perf_stat_t g_st_btn_accept, g_st_btn_led;
static perf_stat_t g_st_isr_task;  /* EXTI -> початок роботи задачі app */
static perf_stat_t g_st_i2c_wait;  /* очікування замка шини задачею sensor */
static perf_stat_t g_st_ctxsw;     /* xTaskNotifyGive -> перша інструкція вищої задачі */
static perf_stat_t g_st_os_tick;   /* обробник тіку ядра (кожен 64-й тік) */
static perf_period_t g_per_tick;
static perf_load_t g_load;
static uint32_t g_load_prev_t, g_load_prev_idle;
static uint32_t g_btn_accepted, g_btn_debounced;
static evt_log_t g_evt;

static volatile uint32_t g_probe_t1; /* os ctxsw: момент пробудження задачі probe */
static uint32_t g_os_tick_n;

/* run-time stats: базові значення лічильників на момент stats reset */
static TaskHandle_t g_rt_task[MAX_TASKS];
static uint32_t g_rt_base[MAX_TASKS];
static uint32_t g_rt_total_base;

/* Хронологія перемикань (trace-макрос) */
static trace_rec_t g_trace[TRACE_SIZE];
static volatile uint32_t g_trace_n;
static volatile uint8_t g_trace_on;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);
/* USER CODE BEGIN PFP */
void app_os_tick_isr(void);
void xPortSysTickHandler(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* ---------------- Шина I2C1 під замком ---------------- */

static uint8_t i2c_lock(void)
{
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
  {
    return 1U; /* до старту планувальника шина одна на всіх */
  }
  SemaphoreHandle_t l = (g_lock_is_sem != 0U) ? g_sem_i2c : g_mtx_i2c;
  uint8_t is_sensor = (xTaskGetCurrentTaskHandle() == g_h_sensor) ? 1U : 0U;
  uint32_t t0 = (is_sensor != 0U) ? platform_perf_now_us() : 0U;
  if (xSemaphoreTake(l, pdMS_TO_TICKS(I2C_LOCK_TIMEOUT_MS)) != pdTRUE)
  {
    g_i2c_lock_fail++;
    return 0U;
  }
  g_i2c_owner = xTaskGetCurrentTaskHandle();
  if (is_sensor != 0U)
  {
    perf_stat_add(&g_st_i2c_wait, platform_perf_now_us() - t0); /* скільки sensor чекав шину */
  }
  return 1U;
}

static void i2c_unlock(void)
{
  if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
  {
    g_i2c_owner = NULL;
    (void)xSemaphoreGive((g_lock_is_sem != 0U) ? g_sem_i2c : g_mtx_i2c);
  }
}

static bus_status_t lk_write(void *ctx, uint8_t a, const uint8_t *d, uint16_t n)
{
  (void)ctx;
  if (i2c_lock() == 0U) { return BUS_ERR_TIMEOUT; }
  bus_status_t st = g_i2c_raw.write(g_i2c_raw.ctx, a, d, n);
  i2c_unlock();
  return st;
}

static bus_status_t lk_read(void *ctx, uint8_t a, uint8_t *d, uint16_t n)
{
  (void)ctx;
  if (i2c_lock() == 0U) { return BUS_ERR_TIMEOUT; }
  bus_status_t st = g_i2c_raw.read(g_i2c_raw.ctx, a, d, n);
  i2c_unlock();
  return st;
}

static bus_status_t lk_mem_write(void *ctx, uint8_t a, uint8_t r, const uint8_t *d, uint16_t n)
{
  (void)ctx;
  if (i2c_lock() == 0U) { return BUS_ERR_TIMEOUT; }
  bus_status_t st = g_i2c_raw.mem_write(g_i2c_raw.ctx, a, r, d, n);
  i2c_unlock();
  return st;
}

static bus_status_t lk_mem_read(void *ctx, uint8_t a, uint8_t r, uint8_t *d, uint16_t n)
{
  (void)ctx;
  if (i2c_lock() == 0U) { return BUS_ERR_TIMEOUT; }
  bus_status_t st = g_i2c_raw.mem_read(g_i2c_raw.ctx, a, r, d, n);
  i2c_unlock();
  return st;
}

static bus_status_t lk_probe(void *ctx, uint8_t a)
{
  (void)ctx;
  if (i2c_lock() == 0U) { return BUS_ERR_TIMEOUT; }
  bus_status_t st = g_i2c_raw.probe(g_i2c_raw.ctx, a);
  i2c_unlock();
  return st;
}

/* OLED: запис даних сторінки (0x40 + 128 байтів) займає шину на десятки мілісекунд.
 * Шматки по OLED_CHUNK байтів з префіксом 0x40 продовжують запис з поточного стовпця
 * (горизонтальна адресація SSD1306), а між шматками замок звільняється — так задача
 * sensor чекає не довше однієї короткої транзакції. */
static bus_status_t oled_write(void *ctx, uint8_t a, const uint8_t *d, uint16_t n)
{
  if (n <= (OLED_CHUNK + 1U) || d[0] != 0x40U)
  {
    return lk_write(ctx, a, d, n);
  }
  uint8_t chunk[OLED_CHUNK + 1U];
  chunk[0] = 0x40U;
  for (uint16_t off = 1U; off < n; off = (uint16_t)(off + OLED_CHUNK))
  {
    uint16_t rem = (uint16_t)(n - off);
    uint16_t len = (rem > (uint16_t)OLED_CHUNK) ? (uint16_t)OLED_CHUNK : rem;
    memcpy(&chunk[1], &d[off], len);
    bus_status_t st = lk_write(ctx, a, chunk, (uint16_t)(len + 1U));
    if (st != BUS_OK)
    {
      return st;
    }
  }
  return BUS_OK;
}

static void bind_locked_buses(void)
{
  g_i2c.ctx = NULL;
  g_i2c.write = lk_write;
  g_i2c.read = lk_read;
  g_i2c.mem_write = lk_mem_write;
  g_i2c.mem_read = lk_mem_read;
  g_i2c.probe = lk_probe;
  g_i2c_oled = g_i2c;
  g_i2c_oled.write = oled_write;
}

/* ---------------- Хуки ядра ---------------- */

void vApplicationStackOverflowHook(TaskHandle_t t, char *name)
{
  (void)t;
  platform_uart_panic_str("\r\nFATAL stack overflow in ");
  platform_uart_panic_str(name);
  platform_uart_panic_str("\r\n");
  taskDISABLE_INTERRUPTS();
  for (;;)
  {
  }
}

void vApplicationMallocFailedHook(void)
{
  /* Не зупиняємо програму: виклик, що не отримав пам'ять, сам обробляє NULL */
  platform_uart_panic_str("\r\nMALLOC FAILED\r\n");
}

void app_trace_switch_in(void)
{
  if (g_trace_on != 0U && g_trace_n < TRACE_SIZE)
  {
    g_trace[g_trace_n].t_us = platform_perf_rt_counter();
    g_trace[g_trace_n].name = pcTaskGetName(NULL);
    g_trace_n++;
  }
}

void app_os_tick_isr(void)
{
  /* Вартість обробника тіку ядра вимірюється на кожному 64-му тіку, щоб сам
   * вимір (два читання часу) не додавав помітного навантаження */
  if ((++g_os_tick_n & 63U) == 0U)
  {
    uint32_t t0 = platform_perf_rt_counter();
    xPortSysTickHandler();
    uint32_t t1 = platform_perf_rt_counter();
    perf_stat_add(&g_st_os_tick, t1 - t0);
  }
  else
  {
    xPortSysTickHandler();
  }
}

/* EXTI: натискання прийнято — розбудити задачу app */
void platform_btn_on_press(uint32_t t_press_us)
{
  BaseType_t woken = pdFALSE;
  if (g_q_app == NULL || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
  {
    return;
  }
  app_ev_t e;
  memset(&e, 0, sizeof(e));
  e.type = APP_EV_BTN;
  e.t_us = t_press_us;
  if (xQueueSendFromISR(g_q_app, &e, &woken) != pdTRUE)
  {
    g_q_app_drop++;
  }
  portYIELD_FROM_ISR(woken);
}

static void app_evt(evt_id_t id, uint32_t t)
{
  taskENTER_CRITICAL();
  evt_log_add(&g_evt, id, t);
  taskEXIT_CRITICAL();
}

/* ---------------- Команди CLI ---------------- */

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

static void app_cli_lock(void *ctx, uint8_t take)
{
  (void)ctx;
  if (take != 0U)
  {
    (void)xSemaphoreTake(g_mtx_rec, portMAX_DELAY);
  }
  else
  {
    (void)xSemaphoreGive(g_mtx_rec);
  }
}

static TaskHandle_t app_task_handle(uint32_t i)
{
  const TaskHandle_t h[MAX_TASKS] = {g_h_app, g_h_sensor, g_h_cli, g_h_oled, g_h_probe, g_h_hog,
                                     xTaskGetIdleTaskHandle()};
  return (i < MAX_TASKS) ? h[i] : NULL;
}

static void app_rt_snapshot(void)
{
  for (uint32_t i = 0U; i < MAX_TASKS; i++)
  {
    TaskHandle_t h = app_task_handle(i);
    g_rt_task[i] = h;
    g_rt_base[i] = (h != NULL) ? ulTaskGetRunTimeCounter(h) : 0U;
  }
  g_rt_total_base = platform_perf_rt_counter();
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
  perf_stat_init(&g_st_isr_task, "isr_to_task");
  perf_stat_init(&g_st_i2c_wait, "i2c_wait");
  perf_stat_init(&g_st_ctxsw, "ctx_switch");
  perf_stat_init(&g_st_os_tick, "os_tick");
  g_btn_accepted = 0U;
  g_btn_debounced = 0U;
  g_q_app_drop = 0U;
  g_i2c_lock_fail = 0U;
  perf_period_init(&g_per_tick, "tick", g_tick_period_ms * 1000U);
  g_stats_reset_ms = platform_tick_ms();
  g_uart_rx_base = platform_uart_rx_bytes();
  g_uart_ore_base = platform_uart_ore_count();
  g_rx_drop_base = platform_uart_rx_q_drop();
  g_mpu_err = 0U;
  g_load_prev_t = platform_perf_now_us();
  g_load_prev_idle = ulTaskGetIdleRunTimeCounter();
  perf_load_init(&g_load, 1000000U, g_load_prev_t);
  app_rt_snapshot();

  for (uint32_t i = 0U; i < 100U; i++)
  {
    uint32_t a = platform_perf_now_us();
    uint32_t b = platform_perf_now_us();
    perf_stat_add(&g_st_overhead, b - a);
  }
}

static void app_put(const char *s)
{
  g_uart.write_str(g_uart.ctx, s);
}

static void app_on_stats(void *ctx, uint8_t reset)
{
  (void)ctx;
  if (reset != 0U)
  {
    app_perf_reset();
    app_put("OK: stats reset\r\n");
    return;
  }

  char line[112];
  snprintf(line, sizeof(line), "RUN fw=%s t_ms=%lu since_reset_ms=%lu period_ms=%lu fault_mpu=%u load_oled=%u\r\n",
           FW_GIT_HASH, (unsigned long)platform_tick_ms(),
           (unsigned long)(platform_tick_ms() - g_stats_reset_ms),
           (unsigned long)g_tick_period_ms, (unsigned)g_fault_mpu, (unsigned)g_load_oled);
  app_put(line);

  const perf_stat_t *stats[] = {
      &g_st_cli, &g_st_sensors, &g_st_rec, &g_st_msg, &g_st_leds,
      &g_st_oled, &g_st_tick, &g_st_loop, &g_st_overhead,
      &g_st_btn_accept, &g_st_btn_led,
      &g_st_isr_task, &g_st_i2c_wait, &g_st_ctxsw, &g_st_os_tick};
  for (uint32_t i = 0U; i < (sizeof(stats) / sizeof(stats[0])); i++)
  {
    (void)perf_stat_format(stats[i], line, sizeof(line));
    app_put(line);
  }
  (void)perf_period_format(&g_per_tick, line, sizeof(line));
  app_put(line);
  snprintf(line, sizeof(line), "JITAT name=%s min_at_us=%lu max_at_us=%lu\r\n",
           g_per_tick.name, (unsigned long)g_per_tick.jit_min_at_us,
           (unsigned long)g_per_tick.jit_max_at_us);
  app_put(line);
  (void)perf_load_format(&g_load, line, sizeof(line));
  app_put(line);
  snprintf(line, sizeof(line), "PERF source=systick reads=%lu glitches=%lu glitch_max_us=%lu glitch_isr=%lu\r\n",
           (unsigned long)platform_perf_reads(),
           (unsigned long)platform_perf_glitches(),
           (unsigned long)platform_perf_glitch_max_us(),
           (unsigned long)platform_perf_glitch_isr());
  app_put(line);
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
      app_put(line);
    }
    uint32_t pn = 0U;
    int32_t pmin = 0;
    int32_t pmax = 0;
    platform_perf_tick_phase(&pn, &pmin, &pmax);
    snprintf(line, sizeof(line), "TICKPHASE n=%lu min_us=%ld max_us=%ld\r\n",
             (unsigned long)pn, (long)pmin, (long)pmax);
    app_put(line);
    snprintf(line, sizeof(line), "GUARD zone_us=20 hits=%lu\r\n",
             (unsigned long)platform_perf_guard_hits());
    app_put(line);
  }
  snprintf(line, sizeof(line), "UART rx_bytes=%lu ore=%lu\r\n",
           (unsigned long)(platform_uart_rx_bytes() - g_uart_rx_base),
           (unsigned long)(platform_uart_ore_count() - g_uart_ore_base));
  app_put(line);
  snprintf(line, sizeof(line), "I2C mpu_err=%lu\r\n", (unsigned long)g_mpu_err);
  app_put(line);
  snprintf(line, sizeof(line), "BTN edges=%lu accepted=%lu missed=%lu\r\n",
           (unsigned long)platform_btn_irq_edges(), (unsigned long)g_btn_accepted,
           (unsigned long)g_q_app_drop);
  app_put(line);
  /* ЛР4: нові рядки (формат рядків ЛР3 вище не змінено) */
  TaskHandle_t own = g_i2c_owner;
  snprintf(line, sizeof(line), "RTOS tick_hz=%lu lock=%s hog_ms=%lu btn_debounced=%lu i2c_lock_fail=%lu i2c_owner=%s oled_stage=%u\r\n",
           (unsigned long)configTICK_RATE_HZ, (g_lock_is_sem != 0U) ? "sem" : "mutex",
           (unsigned long)g_hog_ms, (unsigned long)g_btn_debounced, (unsigned long)g_i2c_lock_fail,
           (own != NULL) ? pcTaskGetName(own) : "none", (unsigned)g_oled_stage);
  app_put(line);
  snprintf(line, sizeof(line), "RXQ len=%u drop=%lu max_fill=%lu\r\n", (unsigned)UART_RX_Q_LEN,
           (unsigned long)(platform_uart_rx_q_drop() - g_rx_drop_base),
           (unsigned long)platform_uart_rx_q_max());
  app_put(line);
}

static void app_print_tasks(void)
{
  static const uint8_t prio[MAX_TASKS] = {PRIO_APP, PRIO_SENSOR, PRIO_CLI, PRIO_OLED, PRIO_PROBE, PRIO_HOG, 0U};
  uint32_t dt_total = platform_perf_rt_counter() - g_rt_total_base;
  char line[112];
  for (uint32_t i = 0U; i < MAX_TASKS; i++)
  {
    TaskHandle_t h = g_rt_task[i];
    if (h == NULL)
    {
      continue;
    }
    uint32_t run = ulTaskGetRunTimeCounter(h) - g_rt_base[i];
    uint32_t pct10 = (dt_total > 0U) ? (uint32_t)(((uint64_t)run * 1000U) / dt_total) : 0U;
    snprintf(line, sizeof(line), "TASK name=%s prio=%u run_us=%lu cpu_pct=%lu.%lu stack_free_min_words=%u\r\n",
             pcTaskGetName(h), (unsigned)prio[i], (unsigned long)run,
             (unsigned long)(pct10 / 10U), (unsigned long)(pct10 % 10U),
             (unsigned)uxTaskGetStackHighWaterMark(h));
    app_put(line);
  }
  snprintf(line, sizeof(line), "TASKS window_us=%lu\r\n", (unsigned long)dt_total);
  app_put(line);
}

static void task_ovf(void *arg);
static void app_os_command(const char *cmd)
{
  char line[96];
  if (strcmp(cmd, "os lock mutex") == 0 || strcmp(cmd, "os lock sem") == 0)
  {
    g_lock_is_sem = (cmd[8] == 's') ? 1U : 0U;
    app_put((g_lock_is_sem != 0U) ? "OK: lock=sem\r\n" : "OK: lock=mutex\r\n");
  }
  else if (strncmp(cmd, "os hog ", 7U) == 0)
  {
    uint32_t ms = 0U;
    const char *p = &cmd[7];
    while (*p >= '0' && *p <= '9')
    {
      ms = ms * 10U + (uint32_t)(*p++ - '0');
    }
    g_hog_ms = ms;
    xTaskNotifyGive(g_h_hog); /* розбудити hog, якщо він спить */
    snprintf(line, sizeof(line), "OK: hog_ms=%lu\r\n", (unsigned long)ms);
    app_put(line);
  }
  else if (strcmp(cmd, "os ctxsw") == 0)
  {
    for (uint32_t i = 0U; i < 100U; i++)
    {
      uint32_t t0 = platform_perf_now_us();
      xTaskNotifyGive(g_h_probe); /* probe має вищий пріоритет: перемикання одразу */
      perf_stat_add(&g_st_ctxsw, g_probe_t1 - t0);
    }
    (void)perf_stat_format(&g_st_ctxsw, line, sizeof(line));
    app_put(line);
  }
  else if (strcmp(cmd, "os stackovf") == 0)
  {
    app_put("OK: ovf stack=64w\r\n");
    (void)xTaskCreate(task_ovf, "ovf", STK_OVF, NULL, PRIO_OLED, NULL);
  }
  else
  {
    app_put("Unknown command. Type 'help'.\r\n");
  }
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
  char line[112];
  if (strncmp(cmd, "set period ", 11U) == 0)
  {
    uint32_t ms = 0U;
    if (app_parse_u32(&cmd[11], &ms) != 0U && ms >= 10U && ms <= 2000U)
    {
      g_tick_period_ms = ms;
      perf_period_init(&g_per_tick, "tick", ms * 1000U);
      snprintf(line, sizeof(line), "OK: period_ms=%lu\r\n", (unsigned long)ms);
      app_put(line);
    }
    else
    {
      app_put("ERR: expected 10..2000\r\n");
    }
    return 1U;
  }
  if (strcmp(cmd, "fault mpu on") == 0 || strcmp(cmd, "fault mpu off") == 0)
  {
    g_fault_mpu = (cmd[11] == 'n') ? 1U : 0U;
    g_mpu.addr7 = (g_fault_mpu != 0U) ? BOARD_NACK_TEST_ADDR7 : BOARD_MPU6050_ADDR7;
    app_put((g_fault_mpu != 0U) ? "OK: fault mpu ON\r\n" : "OK: fault mpu OFF\r\n");
    return 1U;
  }
  if (strcmp(cmd, "load oled on") == 0 || strcmp(cmd, "load oled off") == 0)
  {
    g_load_oled = (cmd[11] == 'n') ? 1U : 0U;
    app_put((g_load_oled != 0U) ? "OK: load oled ON\r\n" : "OK: load oled OFF\r\n");
    return 1U;
  }
  if (strcmp(cmd, "evt") == 0)
  {
    evt_log_dump(&g_evt, &g_uart, FW_GIT_HASH);
    return 1U;
  }
  if (strcmp(cmd, "evt clear") == 0)
  {
    taskENTER_CRITICAL();
    evt_log_init(&g_evt);
    taskEXIT_CRITICAL();
    app_put("OK: event log cleared\r\n");
    return 1U;
  }
  if (strcmp(cmd, "mem") == 0)
  {
    /* stack_* — стек переривань (MSP) після старту ядра; стеки задач — команда tasks */
    snprintf(line, sizeof(line), "MEM stack_used=%lu stack_reserved=%lu heap_used=%lu heap_reserved=%lu\r\n",
             (unsigned long)platform_stack_used_bytes(),
             (unsigned long)platform_stack_reserved_bytes(),
             (unsigned long)platform_heap_used_bytes(),
             (unsigned long)platform_heap_reserved_bytes());
    app_put(line);
    return 1U;
  }
  if (strcmp(cmd, "tasks") == 0)
  {
    app_print_tasks();
    return 1U;
  }
  if (strcmp(cmd, "heap") == 0)
  {
    snprintf(line, sizeof(line), "HEAP free=%u min_ever_free=%u total=%u\r\n",
             (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize(),
             (unsigned)configTOTAL_HEAP_SIZE);
    app_put(line);
    return 1U;
  }
  if (strcmp(cmd, "trace on") == 0)
  {
    g_trace_n = 0U;
    g_trace_on = 1U;
    app_put("OK: trace on\r\n");
    return 1U;
  }
  if (strcmp(cmd, "trace off") == 0 || strcmp(cmd, "trace") == 0)
  {
    g_trace_on = 0U;
    uint32_t n = g_trace_n;
    for (uint32_t i = 0U; i < n; i++)
    {
      snprintf(line, sizeof(line), "TRACE i=%lu t_us=%lu task=%s\r\n", (unsigned long)i,
               (unsigned long)g_trace[i].t_us, g_trace[i].name);
      app_put(line);
    }
    return 1U;
  }
  if (strncmp(cmd, "os ", 3U) == 0)
  {
    app_os_command(cmd);
    return 1U;
  }
  return 0U;
}

/* ---------------- Задачі ---------------- */

static void oled_render(const oled_snap_t *s)
{
  char line[SSD1306_MAX_COLS + 1U];
  (void)ssd1306_draw_line(&g_oled, 0U, "INCIDENT RECORDER");
  snprintf(line, sizeof(line), "ST:%-8s EV:%u", rec_state_str((RecState)s->state), (unsigned int)s->total_events);
  (void)ssd1306_draw_line(&g_oled, 2U, line);
  if (s->has_last != 0U)
  {
    snprintf(line, sizeof(line), "LAST:%-5s #%u", rec_trigger_str((RecTrigger)s->last_trig), (unsigned int)s->last_id);
  }
  else
  {
    snprintf(line, sizeof(line), "LAST:NONE");
  }
  (void)ssd1306_draw_line(&g_oled, 4U, line);
  snprintf(line, sizeof(line), "LDR:%-4u dA:%lu", (unsigned int)s->ldr, (unsigned long)s->delta_acc);
  (void)ssd1306_draw_line(&g_oled, 6U, line);
}

/* oled (пріоритет 1): довга операція, яку витісняють усі інші задачі */
static void task_oled(void *arg)
{
  (void)arg;
  oled_snap_t s;
  for (;;)
  {
    g_oled_stage = 0U;
    (void)xQueueReceive(g_q_oled, &s, portMAX_DELAY);
    g_oled_stage = 1U;
    uint32_t t0 = platform_perf_now_us();
    if (g_load_oled != 0U)
    {
      g_oled.cache_valid[6] = 0U; /* S3: рядок LDR перемальовується щоразу */
    }
    oled_render(&s);
    uint32_t t1 = platform_perf_now_us();
    perf_stat_add(&g_st_oled, t1 - t0);
    if ((t1 - t0) > 5000U)
    {
      app_evt(EVT_OLED_START, t0);
      app_evt(EVT_OLED_DONE, t1);
    }
  }
}

/* sensor (пріоритет 3): строгий період через xTaskDelayUntil */
static void task_sensor(void *arg)
{
  (void)arg;
  uint32_t err_run = 0U;
  TickType_t last = xTaskGetTickCount();
  for (;;)
  {
    xTaskDelayUntil(&last, pdMS_TO_TICKS(g_tick_period_ms));
    platform_probe_tick_on();
    uint32_t t_tick = platform_perf_now_us();
    perf_period_mark(&g_per_tick, t_tick); /* джитер — одразу після пробудження */

    app_ev_t e;
    memset(&e, 0, sizeof(e));
    e.type = APP_EV_SAMPLE;
    e.t_us = t_tick;
    mpu6050_raw_t acc = {0, 0, 0};
    bus_status_t st = mpu6050_read_accel_raw(&g_mpu, &acc);
    if (st != BUS_OK)
    {
      g_mpu_err++;
      err_run++;
      acc.ax = g_last.ax; /* попереднє значення лишається */
      acc.ay = g_last.ay;
      acc.az = g_last.az;
    }
    else
    {
      if (err_run >= FAULT_ERR_LIMIT)
      {
        app_put("[FAULT] MPU6050 recovered\r\n");
      }
      err_run = 0U;
    }
    if (err_run == FAULT_ERR_LIMIT)
    {
      app_put("[FAULT] MPU6050 not responding\r\n");
    }
    (void)ldr_read_raw(&g_ldr, &e.ldr);
    e.ax = acc.ax;
    e.ay = acc.ay;
    e.az = acc.az;
    uint32_t t1 = platform_perf_now_us();
    perf_stat_add(&g_st_sensors, t1 - t_tick);

    if (xQueueSend(g_q_app, &e, 0) != pdTRUE)
    {
      g_q_app_drop++;
    }

    /* Завантаження CPU: усе, крім часу idle, за вікно 1 с */
    uint32_t idle = ulTaskGetIdleRunTimeCounter();
    uint32_t now = platform_perf_now_us();
    uint32_t dt = now - g_load_prev_t;
    uint32_t di = idle - g_load_prev_idle;
    perf_load_add_busy(&g_load, (dt > di) ? (dt - di) : 0U);
    (void)perf_load_update(&g_load, now);
    g_load_prev_t = now;
    g_load_prev_idle = idle;

    platform_probe_tick_off();
    perf_stat_add(&g_st_tick, now - t_tick);
  }
}

/* app (пріоритет 4): власник автомата станів; реагує на кнопку одразу після EXTI */
static void task_app(void *arg)
{
  (void)arg;
  uint8_t blink = 0U;
  app_ev_t e;
  for (;;)
  {
    (void)xQueueReceive(g_q_app, &e, portMAX_DELAY);
    uint32_t t_start = platform_perf_now_us();
    uint32_t now_ms = platform_tick_ms();

    (void)xSemaphoreTake(g_mtx_rec, portMAX_DELAY);
    RecState prev_state = g_rec.state;
    uint8_t new_ev = 0U;
    uint8_t accepted = 0U;
    if (e.type == APP_EV_BTN)
    {
      perf_stat_add(&g_st_isr_task, t_start - e.t_us);
      uint32_t prev_btn_ms = g_rec.btn_last_ms;
      (void)rec_step(&g_rec, now_ms, g_last.ax, g_last.ay, g_last.az, g_last.ldr, 1U);
      g_rec.btn_prev = 0U; /* фронт дає EXTI; рівень кнопки не потрібен */
      accepted = (g_rec.btn_last_ms != prev_btn_ms || prev_state != g_rec.state) ? 1U : 0U;
      platform_btn_irq_clear();
    }
    else
    {
      g_last = e;
      new_ev = rec_step(&g_rec, now_ms, e.ax, e.ay, e.az, e.ldr, 0U);
      blink ^= 1U;
    }
    uint32_t t0 = platform_perf_now_us();
    perf_stat_add(&g_st_rec, t0 - t_start);

    if (e.type == APP_EV_BTN)
    {
      app_evt(EVT_BTN_PRESS, e.t_us);
      if (accepted != 0U)
      {
        perf_stat_add(&g_st_btn_accept, t0 - e.t_us);
        app_evt(EVT_BTN_ACCEPT, t0);
        g_btn_accepted++;
      }
      else
      {
        g_btn_debounced++; /* відсічено антибрязкотом 250 мс (FR-5) */
      }
    }

    /* T7: світлодіоди — одразу, до повідомлення */
    uint8_t arm_led = (g_rec.state == REC_STATE_ARMED || g_rec.state == REC_STATE_ALERT) ? 1U : 0U;
    uint8_t alert_led = (g_rec.state == REC_STATE_ALERT && blink != 0U) ? 1U : 0U;
    platform_leds_set(arm_led, alert_led);
    uint32_t t1 = platform_perf_now_us();
    perf_stat_add(&g_st_leds, t1 - t0);
    if (accepted != 0U)
    {
      perf_stat_add(&g_st_btn_led, t1 - e.t_us);
      app_evt(EVT_LED_UPDATE, t1);
    }

    oled_snap_t s;
    s.state = (uint8_t)g_rec.state;
    s.total_events = g_rec.total_events;
    const RecEvent *last = rec_get_last_event(&g_rec);
    s.has_last = (last != NULL) ? 1U : 0U;
    s.last_trig = (last != NULL) ? (uint8_t)last->trigger : 0U;
    s.last_id = (last != NULL) ? last->id : 0U;
    s.ldr = g_last.ldr;
    s.delta_acc = g_rec.last_delta_acc;

    char msg[112];
    msg[0] = '\0';
    if (new_ev != 0U && last != NULL)
    {
      app_evt(EVT_ALERT, t1);
      snprintf(msg, sizeof(msg), "[ALERT #%u] t=%lu ms | TRIG=%s | dACC=%lu | LDR=%u\r\n",
               (unsigned int)last->id, (unsigned long)last->uptime_ms,
               rec_trigger_str(last->trigger), (unsigned long)last->delta_acc,
               (unsigned int)last->ldr);
    }
    else if (g_rec.state != prev_state)
    {
      snprintf(msg, sizeof(msg), "[STATE] %s -> %s\r\n",
               rec_state_str(prev_state), rec_state_str(g_rec.state));
    }
    (void)xSemaphoreGive(g_mtx_rec);

    (void)xQueueOverwrite(g_q_oled, &s); /* oled перемалює, коли отримає процесор */

    if (msg[0] != '\0')
    {
      uint32_t tm = platform_perf_now_us();
      app_put(msg); /* блокувальна передача, як у ЛР3 */
      perf_stat_add(&g_st_msg, platform_perf_now_us() - tm);
    }
  }
}

/* cli (пріоритет 2): блокується до появи байта в черзі RX */
static void task_cli(void *arg)
{
  (void)arg;
  /* Старт: самоперевірка і банер (стек задачі cli найбільший) */
  app_put("\r\n=== STM32 Incident Recorder (v4.0 freertos) FW git=" FW_GIT_HASH " ===\r\n");
  (void)selftest_run(&g_mpu, &g_oled, &g_ldr, &g_uart, NULL);
  app_put("[BOOT] MPU=0x68 | State=DISARMED | Type 'help' or press BTN\r\n"); /* як у ЛР3 */
  app_perf_reset();

  for (;;)
  {
    platform_uart_wait_rx();
    uint32_t t0 = platform_perf_now_us();
    (void)xSemaphoreTake(g_mtx_rec, portMAX_DELAY);
    app_ev_t s = g_last;
    (void)xSemaphoreGive(g_mtx_rec);
    uint32_t rx = cli_poll(&g_cli, &g_rec, platform_tick_ms(), s.ax, s.ay, s.az, s.ldr);
    if (rx != 0U)
    {
      perf_stat_add(&g_st_cli, platform_perf_now_us() - t0);
    }
  }
}

/* probe (пріоритет 5): вимір перемикання контексту (os ctxsw) */
static void task_probe(void *arg)
{
  (void)arg;
  for (;;)
  {
    (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    g_probe_t1 = platform_perf_now_us();
  }
}

/* hog (пріоритет 2): навантаження середнього пріоритету для сценаріїв інверсії і голодування.
 * Без навантаження (os hog 0) задача спить до команди і не з'являється в trace.
 * Активне очікування рахує тіки ядра, а не platform_perf_now_us(): мільйони читань
 * мікросекундного годинника сповільнювали симуляцію Wokwi в кілька разів. */
static void task_hog(void *arg)
{
  (void)arg;
  for (;;)
  {
    uint32_t ms = g_hog_ms;
    if (ms == 0U)
    {
      (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY); /* будить команда os hog */
      continue;
    }
    TickType_t t0 = xTaskGetTickCount();
    while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(ms))
    {
      /* активне очікування: задача не блокується */
    }
    if (ms < 500U)
    {
      vTaskDelay(pdMS_TO_TICKS(500U - ms));
    }
  }
}

/* ovf: навмисне переповнення стека (os stackovf). Глибина рекурсії зростає на один
 * кадр за ітерацію, тому стек виходить за межу поступово: кадр, що вперше зачепить
 * контрольну зону (configCHECK_FOR_STACK_OVERFLOW = 2), буде виявлено при найближчому
 * перемиканні (vTaskDelay), поки пошкоджено лише кілька байтів за межею. */
static __attribute__((noinline)) uint32_t ovf_fill(uint32_t depth)
{
  volatile uint8_t buf[8];
  for (uint32_t i = 0U; i < sizeof(buf); i++)
  {
    buf[i] = 0x5AU;
  }
  return (depth == 0U) ? buf[0] : (ovf_fill(depth - 1U) + buf[7]); /* не хвостовий виклик */
}

static void task_ovf(void *arg)
{
  (void)arg;
  for (uint32_t d = 0U;; d++)
  {
    (void)ovf_fill(d);
    vTaskDelay(pdMS_TO_TICKS(10U));
  }
}

static void app_create(TaskFunction_t f, const char *name, uint16_t words, UBaseType_t prio, TaskHandle_t *h)
{
  if (xTaskCreate(f, name, words, NULL, prio, h) != pdPASS)
  {
    platform_uart_panic_str("FATAL task create failed: ");
    platform_uart_panic_str(name);
    platform_uart_panic_str("\r\n");
  }
}
/* USER CODE END 0 */

/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void)
{

  /* USER CODE BEGIN 1 */
  platform_stack_paint(); /* ЛР3, §5.4: фарбування стека (MSP) — до будь-яких інших викликів */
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
  evt_log_init(&g_evt);
  platform_i2c_bind(&g_i2c_raw, &hi2c1);
  bind_locked_buses();
  platform_adc_bind(&g_adc, &hadc1);
  platform_uart_bind(&g_uart, &huart2);

  uint8_t mpu_id = 0U;
  (void)mpu6050_init(&g_mpu, &g_i2c, BOARD_MPU6050_ADDR7, &mpu_id);
  (void)ssd1306_init(&g_oled, &g_i2c_oled, BOARD_SSD1306_ADDR7);
  (void)ldr_init(&g_ldr, &g_adc, LDR_DEFAULT_VREF_MV);
  rec_init(&g_rec);
  CliCallbacks cbs = {NULL, app_on_selftest, app_on_diag_nack, app_on_stats, app_on_command, app_cli_lock};
  cli_init(&g_cli, &g_uart, &cbs);
  perf_stat_init(&g_st_os_tick, "os_tick");
  perf_stat_init(&g_st_ctxsw, "ctx_switch");

  /* Об'єкти ядра створюються до старту планувальника (методичка ЛР4, п. 3) */
  g_q_app = xQueueCreate(Q_APP_LEN, sizeof(app_ev_t));
  g_q_oled = xQueueCreate(1U, sizeof(oled_snap_t));
  g_mtx_rec = xSemaphoreCreateMutex();
  g_mtx_i2c = xSemaphoreCreateMutex();
  g_sem_i2c = xSemaphoreCreateBinary();
  if (g_sem_i2c != NULL)
  {
    (void)xSemaphoreGive(g_sem_i2c);
  }
  if (g_q_app == NULL || g_q_oled == NULL || g_mtx_rec == NULL || g_mtx_i2c == NULL || g_sem_i2c == NULL)
  {
    platform_uart_panic_str("FATAL kernel object create failed\r\n");
  }
  platform_uart_rtos_init(UART_RX_Q_LEN);
  platform_btn_irq_init();

  app_create(task_app, "app", STK_APP, PRIO_APP, &g_h_app);
  app_create(task_sensor, "sensor", STK_SENSOR, PRIO_SENSOR, &g_h_sensor);
  app_create(task_cli, "cli", STK_CLI, PRIO_CLI, &g_h_cli);
  app_create(task_oled, "oled", STK_OLED, PRIO_OLED, &g_h_oled);
  app_create(task_probe, "probe", STK_PROBE, PRIO_PROBE, &g_h_probe);
  app_create(task_hog, "hog", STK_HOG, PRIO_HOG, &g_h_hog);

  /* uwTick рахує мілісекунди і за configTICK_RATE_HZ != 1000 */
  uwTickFreq = (HAL_TickFreqTypeDef)(1000U / configTICK_RATE_HZ);
  vTaskStartScheduler();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* Сюди потрапляємо лише якщо ядру не вистачило heap для задачі idle */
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