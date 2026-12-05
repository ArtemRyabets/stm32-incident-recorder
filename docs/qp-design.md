# Проєкт активних об'єктів (ЛР5, QP/C 8.1.6 на FreeRTOS V11.3.3)

Прошивка реалізує ті самі вимоги PRD, що й ЛР3–ЛР4, але кожну задачу ЛР4 перетворено на активний об'єкт (AO) QP/C із власною машиною станів, власною чергою подій і власною задачею FreeRTOS. Порт: `firmware/Middlewares/qpc/ports/freertos`; конфігурація: `firmware/App/Inc/qp_config.h`, `firmware/Core/Inc/FreeRTOSConfig.h`. QP/C поширюється за ліцензією GPLv3 (див. `README.md`).

## 1. Активні об'єкти і пріоритети

Пріоритети призначено за терміновістю вимог PRD (як у ЛР4) з одним правилом QP/C (п. 5.8 методички): AO-власник ресурсу стоїть вище за всіх своїх клієнтів.

Таблиця 1 — AO

| AO | Пріоритет | Черга | Стек, слова (вільно після S3) | Машина станів | Вимоги PRD | Обґрунтування пріоритету |
|---|---|---|---|---|---|---|
| Controller | 6 | 8 | 224 (27) | ієрархічна: `active ⊃ {disarmed, guarded ⊃ {armed, alert}}` | FR-1, FR-2, FR-4, FR-5 | найкоротша вимога до реакції (кнопка); не є клієнтом Bus, тому стоїть вище за стелю шини |
| Bus | 5 | 8 | 112 (39) | `serving / fault` | спільна шина I²C | власник шини, вище за клієнтів Sensor, Console, Display |
| Sensor | 4 | 4 | 112 (28) | ієрархічна: `active ⊃ {idle, reading, fault}` | FR-2, FR-3 | строгий період опитування |
| Console | 3 | 12 + defer 6 | 256 (29) | ієрархічна: `common ⊃ {waitBus, ready}` | FR-7 | команди не губляться під час довгих операцій |
| Hog | 2 | 4 | 64 (35) | `idle / busy` | — | лише сценарії п. 9.2 |
| Display | 1 | 6 | 192 (25) | `idle / drawing` | FR-6 | найдовша і найменш термінова операція |

Початковий варіант мав Bus = 6, Controller = 5 (як у прикладі методички). Трасування показало, що один обмін OLED займає Bus на 11,2 мс, і стільки ж чекали кнопка і тік Sensor (журнал проблем, проблема 3). Controller не працює з шиною, тому піднятий вище за Bus: це не порушує правила «власник вище за клієнтів», а лише ставить не-клієнта вище за стелю ресурсу.

Порядок старту (`main.c`): Bus, Display, Console, Hog, Sensor, Controller. `QActive_start()` одразу виконує початковий перехід, а початковий перехід Controller надсилає `OLED_SNAP` у Display, тому Display має бути запущений раніше (журнал проблем, проблема 1).

## 2. Події

Таблиця 2 — Сигнали

| Сигнал | Тип події | Від кого | Кому | Спосіб |
|---|---|---|---|---|
| `SAMPLE_READY` | `SmallEvt` (ACC, LDR) | Sensor | Controller | публікація |
| `ALARM` | `QEvt` (статична) | Controller | підписники | публікація |
| `BTN_PRESS` | `SmallEvt` (мітка ISR) | EXTI | Controller | `QACTIVE_POST_X_FROM_ISR`, запас 0 |
| `CMD_LINE` | `LineEvt` (рядок) | USART2 RX ISR | Console | `QACTIVE_POST_X_FROM_ISR` |
| `BUS_REQ` | `BusReqEvt` (op, addr, reg, len, data, `replyTo`) | Sensor, Display, Console | Bus | `QACTIVE_POST` |
| `BUS_DONE` | `SmallEvt` (статус, дані) | Bus | `replyTo` | `QACTIVE_POST` |
| `BUS_RECOVER` | часова подія 10 мс | тік | Bus | `QTimeEvt` |
| `SENSOR_TICK`, `SENSOR_RETRY` | часові події (період, 100 мс) | тік | Sensor | `QTimeEvt` |
| `OLED_SNAP` | `SmallEvt` (знімок стану) | Controller | Display | `QACTIVE_POST_X`, запас 1 |
| `PRINT_LINE`, `PRINT_CONST` | `LineEvt` / вказівник на рядок | усі | Console | `QACTIVE_POST_X`, запас 1 |
| `CMD_REC`, `SENSOR_SET_*`, `BUS_SET_FAULT`, `OLED_SET_LOAD`, `HOG_SET` | `SmallEvt` | Console | відповідні AO | `QACTIVE_POST` |
| `HOG_STEP`, `HOG_WAKE`, `CONSOLE_START` | статичні / часові | сам AO | сам AO | `QACTIVE_POST` собі, `QTimeEvt` |

Пули подій: `SmallEvt` × 18, `BusReqEvt` × 8, `LineEvt` × 10 (у порядку зростання розміру). `QACTIVE_POST` (без запасу) використано там, де втрата події — помилка проєкту (запит до шини, відповідь шини); `QACTIVE_POST_X` — там, де втрату можна пережити і порахувати (рядки виводу, знімок для OLED, події з ISR).

## 3. Заміна механізмів ЛР4

Таблиця 3 — Що чим замінено

| ЛР4 (FreeRTOS) | ЛР5 (QP/C) |
|---|---|
| задача `app` (4), черга `qApp` | AO Controller (6), черга подій; кнопка і вибірки — події `BTN_PRESS`, `SAMPLE_READY` |
| задача `sensor` (3), `xTaskDelayUntil` | AO Sensor (4), часова подія `SENSOR_TICK` (`QTimeEvt_armX` з періодом) |
| задача `cli` (2), черга RX USART2 | AO Console (3), подія `CMD_LINE` від ISR; під час самоперевірки команди відкладаються (`QActive_defer`) |
| задача `oled` (1), черга `qOled` довжини 1 з перезаписом | AO Display (1); «останній знімок» — поле `pending` у стані `drawing` |
| задача `hog` (2), сповіщення | AO Hog (2), подія `HOG_SET` і самонадсилання `HOG_STEP` |
| задача `probe` (5), сповіщення | вимір перемикання контексту виконує BSP (`os ctxsw`), окремий AO не потрібен |
| м'ютекс шини I²C | AO-власник Bus: черга Bus — черга запитів, обмін виконується в одному RTC-кроці |
| м'ютекс `Recorder` | стан `Recorder` належить лише Controller; Console надсилає `CMD_REC` і отримує відповідь рядком |
| м'ютекс `tx` UART | вивід лише в Console (`PRINT_LINE`, `PRINT_CONST`) |
| критична секція журналу `evt` | без змін (BSP, вимірювальний код ЛР3) |

## 4. AO-власники ресурсів

**Bus (шина I²C: MPU6050, SSD1306).** Клієнти: Sensor (читання 14 Б, кожен тік), Display (запис вікна 7 Б і блоків по 4 Б), Console (самоперевірка, `diag nack`). Протокол: `BUS_REQ` з полем `replyTo` → один обмін у RTC-кроці → `BUS_DONE` зі статусом і даними. Пріоритет 5 вищий за всіх клієнтів (4, 3, 1). Збої: після трьох помилок поспіль Bus переходить у `fault`, перезапускає периферію (`bsp_i2c_recover`), раз на 10 мс пробує відновитися і поки що одразу відповідає клієнтам помилкою, щоб ніхто не чекав вічно. Запити до адреси 0x69 (навмисний NACK сценарію відмови MPU) не рахуються як збій шини.

**Console (UART TX).** Єдиний AO, що пише в USART2. Інші AO надсилають рядок подією; передача — регістрова з очікуванням TXE, тобто вивід займає RTC-крок Console (≈ 0,5–1,6 мс на рядок, `msg` у S3), але Console має пріоритет 3 і не затримує Controller, Bus і Sensor. Наслідок: посимвольне ехо з ISR прибрано, ехо рядка виводиться після Enter (відхилення від ЛР3–ЛР4, пояснене п. 4.1).

## 5. Перевірка принципів (п. 4.4)

```text
$ grep -rnE 'xSemaphore|xQueue|vTaskDelay|TaskNotify|EventGroup|xTimer' firmware/App --include='*.c' --exclude=bsp.c --exclude=main.c
$ grep -rn 'HAL_Delay' firmware/App
```

Обидві команди повертають порожній результат (перевірено на `340c325`). Винятки (лише у варіантних збірках сценаріїв, за макросами, не в основній збірці): `APP_MUTEX_BUS` (м'ютекс у BSP для п. 9.3.1), `APP_BLOCK_HANDLER` (`vTaskDelay` через `bsp_delay_ms_mutant` для п. 9.3.2).

## 6. Конфігурація

| Параметр | Значення | Причина |
|---|---|---|
| `configTICK_RATE_HZ` | 1000 (варіант 500) | роздільність часових подій 1 мс |
| `configSUPPORT_STATIC_ALLOCATION` / `DYNAMIC` | 1 / 0 | черги і стеки AO статичні, `heap_4` прибрано |
| `configUSE_TICK_HOOK` | 1 | `QTIMEEVT_TICK_FROM_ISR` у `vApplicationTickHook` |
| `QF_MAX_ACTIVE` / `QF_MAX_EPOOL` | 8 / 3 | 6 AO, 3 пули |
| `QF_EQUEUE_CTR_SIZE`, `QF_MPOOL_CTR_SIZE`, `QF_TIMEEVT_CTR_SIZE` | 1, 1, 2 | черги ≤ 255, пули ≤ 255, тайм-аути до 65 с |
| `_Min_Stack_Size` (MSP) | 0x360 | при 0x300 зайнято 736 з 768 Б (журнал проблем, проблема 6) |
| `OLED_CHUNK_BYTES` | 4 | обмін OLED ≈ 3,3 мс замість 11,2 мс (проблема 3) |

## 7. Діаграми

`docs/statecharts/`: `bus`, `sensor`, `controller`, `console`, `display`, `hog` (машини станів, назви станів і сигналів збігаються з кодом), `interaction` (взаємодія AO), `sequence_S3` (фрагмент S3). Джерела — `.dot` (Graphviz), зображення — `.svg` і `.png` (`dot -Tsvg`).