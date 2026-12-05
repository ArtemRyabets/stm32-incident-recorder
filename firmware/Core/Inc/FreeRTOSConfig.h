/*
 * FreeRTOSConfig.h — конфігурація ядра FreeRTOS для STM32 Incident Recorder (ЛР4).
 *
 * Ядро: FreeRTOS-Kernel V11.3.3, порт GCC/ARM_CM0 (STM32C031C6 — Cortex-M0+).
 * Біля кожного параметра, який відрізняється від типового значення з прикладів
 * FreeRTOS, коротко пояснено, навіщо його змінено.
 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

extern uint32_t SystemCoreClock;

/* ---------------- Планувальник ---------------- */
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
/* Cortex-M0+ не має інструкції CLZ — оптимізований вибір задачі недоступний */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configUSE_TICKLESS_IDLE                 0
#define configCPU_CLOCK_HZ                      ( SystemCoreClock )
/* Частота тіку: 1000 Гц, як і тік HAL у ЛР3 (SysTick, 1 мс). Для сценарію
 * «вплив частоти тіку» (методичка ЛР4, п. 7.2) перевизначається під час
 * збирання: make build FW_DEFS="-DAPP_TICK_RATE_HZ=500" (нижче 500 Гц часова
 * база вимірювань переповнює 32-бітне множення, див. platform_perf.h) */
#ifndef APP_TICK_RATE_HZ
#define APP_TICK_RATE_HZ                        1000
#endif
#define configTICK_RATE_HZ                      ( ( uint32_t ) APP_TICK_RATE_HZ )
/* 0 — idle, 1..5 — робочі задачі (див. docs/rtos-design.md) */
#define configMAX_PRIORITIES                    6
#define configMINIMAL_STACK_SIZE                ( ( uint16_t ) 64 )
#define configMAX_TASK_NAME_LEN                 8
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                 1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   1
#define configQUEUE_REGISTRY_SIZE               0
#define configUSE_QUEUE_SETS                    0
/* newlib-nano: malloc у прошивці не викликається (у ЛР3 heap_used = 0),
 * а snprintf із цілими форматами не використовує спільний стан _reent,
 * тому окрема структура _reent на кожну задачу не потрібна */
#define configUSE_NEWLIB_REENTRANT              0

/* ---------------- Пам'ять ядра ---------------- */
#define configSUPPORT_STATIC_ALLOCATION         0
#define configSUPPORT_DYNAMIC_ALLOCATION        1
/* heap_4: стеки задач, TCB, черги, stream buffer-и. Розмір підібрано за
 * вимірюванням xPortGetMinimumEverFreeHeapSize() (команда heap) */
#ifndef APP_HEAP_SIZE
#define APP_HEAP_SIZE                           7168
#endif
#define configTOTAL_HEAP_SIZE                   ( ( size_t ) APP_HEAP_SIZE )
#define configAPPLICATION_ALLOCATED_HEAP        0

/* ---------------- Хуки і діагностика ---------------- */
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configUSE_MALLOC_FAILED_HOOK            1
#define configUSE_DAEMON_TASK_STARTUP_HOOK      0
/* Метод 2: перевірка шаблону в кінці стека при кожному перемиканні.
 * Для сценарію «що буде без контролю» збирається з FW_DEFS="-DAPP_STACK_CHECK=0" */
#ifndef APP_STACK_CHECK
#define APP_STACK_CHECK                         2
#endif
#define configCHECK_FOR_STACK_OVERFLOW          APP_STACK_CHECK
/* Команда tasks бере дані по відомих дескрипторах задач (ulTaskGetRunTimeCounter,
 * uxTaskGetStackHighWaterMark) — uxTaskGetSystemState/vTaskList не потрібні */
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0

/* Run-time stats: лічильник часу — мікросекундна часова база з ЛР3
 * (SysTick + uwTick), бо на Cortex-M0+ немає DWT->CYCCNT */
#define configGENERATE_RUN_TIME_STATS           1
#define configRUN_TIME_COUNTER_TYPE             uint32_t
#ifndef __ASSEMBLER__
uint32_t platform_perf_rt_counter(void);
void app_trace_switch_in(void);
#endif
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS()
#define portGET_RUN_TIME_COUNTER_VALUE()        platform_perf_rt_counter()

/* Хронологія виконання задач (методичка ЛР4, п. 6.5): кожне перемикання
 * пишеться в кільцевий буфер з міткою часу */
#define traceTASK_SWITCHED_IN()                 app_trace_switch_in()

/* ---------------- Набір механізмів ---------------- */
#define configUSE_CO_ROUTINES                   0
/* Програмні таймери не потрібні (періодику дає xTaskDelayUntil), а timers.c
 * і службова задача коштували б Flash і RAM */
#define configUSE_TIMERS                        0
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configUSE_EVENT_GROUPS                  0
/* UART RX/TX — через черги (див. docs/rtos-design.md): stream_buffer.c не збирається, економія ~1.7 КБ Flash */
#define configUSE_STREAM_BUFFERS                0

/* ---------------- Порт ARM_CM0 ---------------- */
#define configENABLE_MPU                        0
#define configENABLE_TRUSTZONE                  0
#define configENABLE_FPU                        0
/* SVC_Handler і PendSV_Handler порту стоять у таблиці векторів напряму. Перевірка
 * установки обробників працює через configASSERT, тому ввімкнена лише разом з ним */
#if defined( APP_ASSERT ) && ( APP_ASSERT == 1 )
#define configCHECK_HANDLER_INSTALLATION        1
#else
#define configCHECK_HANDLER_INSTALLATION        0
#endif
/* Cortex-M0+ (ARMv6-M) не має регістра BASEPRI: критичні секції ядра
 * маскують усі переривання через PRIMASK, тому configMAX_SYSCALL_INTERRUPT_PRIORITY
 * і групи пріоритетів NVIC у цьому порту не використовуються */

/* configASSERT: у вимірюваній збірці вимкнено — ~1 КБ Flash (перевірки в ядрі),
 * без яких прошивка не вміщується в 32 КБ. Для налагодження:
 * make build FW_DEFS="-DAPP_ASSERT=1" (тоді збірка може не вміститися у Flash). */
#if defined( APP_ASSERT ) && ( APP_ASSERT == 1 )
#define configASSERT( x )                       \
    if( ( x ) == 0 ) { __asm volatile ( "cpsid i" ); for( ;; ) { } }
#endif

/* ---------------- Підключені функції API ---------------- */
#define INCLUDE_vTaskPrioritySet                0
#define INCLUDE_uxTaskPriorityGet               0
#define INCLUDE_vTaskDelete                     0
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_xTaskDelayUntil                 1
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_uxTaskGetStackHighWaterMark     1
#define INCLUDE_xTaskGetIdleTaskHandle          1

#endif /* FREERTOS_CONFIG_H */