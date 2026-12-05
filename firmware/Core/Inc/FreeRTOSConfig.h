#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

extern uint32_t SystemCoreClock;

#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configUSE_TICKLESS_IDLE                 0
#define configCPU_CLOCK_HZ                      ( SystemCoreClock )
#ifndef APP_TICK_RATE_HZ
#define APP_TICK_RATE_HZ                        1000
#endif
#define configTICK_RATE_HZ                      ( ( uint32_t ) APP_TICK_RATE_HZ )
#define configMAX_PRIORITIES                    8
#define configMINIMAL_STACK_SIZE                ( ( uint16_t ) 64 )
#define configMAX_TASK_NAME_LEN                 8
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                 1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   1
#define configQUEUE_REGISTRY_SIZE               0
#define configUSE_QUEUE_SETS                    0
#define configUSE_NEWLIB_REENTRANT              0

/* LR5: 100% static allocation for QP/C FreeRTOS port (no heap_4.c) */
#define configSUPPORT_STATIC_ALLOCATION         1
#define configSUPPORT_DYNAMIC_ALLOCATION        0

/* Hooks & diagnostics */
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     1
#define configUSE_MALLOC_FAILED_HOOK            0
#define configUSE_DAEMON_TASK_STARTUP_HOOK      0
#ifndef APP_STACK_CHECK
#define APP_STACK_CHECK                         2
#endif
#define configCHECK_FOR_STACK_OVERFLOW          APP_STACK_CHECK
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0

/* Run-time stats (same SysTick us clock as LR3/LR4) */
#define configGENERATE_RUN_TIME_STATS           1
#define configRUN_TIME_COUNTER_TYPE             uint32_t

#ifndef __ASSEMBLER__
uint32_t platform_perf_rt_counter(void);
void app_trace_switch_in(void);
void bsp_trace_queue_rx(const void *q, unsigned long waiting);
#endif
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS()
#define portGET_RUN_TIME_COUNTER_VALUE()        platform_perf_rt_counter()

#define traceTASK_SWITCHED_IN()                 app_trace_switch_in()
#define traceQUEUE_RECEIVE(pxQueue)             bsp_trace_queue_rx((pxQueue), (unsigned long)(pxQueue)->uxMessagesWaiting)

/* Mechanisms: 0 mutexes/timers/streams in main QP/C build */
#define configUSE_CO_ROUTINES                   0
#define configUSE_TIMERS                        0
#ifdef APP_MUTEX_BUS
#define configUSE_MUTEXES                       1
#else
#define configUSE_MUTEXES                       0
#endif
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configUSE_EVENT_GROUPS                  0
#define configUSE_STREAM_BUFFERS                0

/* Cortex-M0+ port */
#define configENABLE_MPU                        0
#define configENABLE_TRUSTZONE                  0
#define configENABLE_FPU                        0
#define configCHECK_HANDLER_INSTALLATION        0

/* Minimal API set */
#define INCLUDE_vTaskPrioritySet                0
#define INCLUDE_uxTaskPriorityGet               0
#define INCLUDE_vTaskDelete                     0
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_xTaskDelayUntil                 0
#ifdef APP_BLOCK_HANDLER
#define INCLUDE_vTaskDelay                      1
#else
#define INCLUDE_vTaskDelay                      0
#endif
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_uxTaskGetStackHighWaterMark     1
#define INCLUDE_xTaskGetIdleTaskHandle          1

#endif /* FREERTOS_CONFIG_H */
