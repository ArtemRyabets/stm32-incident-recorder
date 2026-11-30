# Фінальний звіт — STM32 Incident Recorder

## 1. Огляд виконаної роботи
У межах проєкту (Форма В, симулятор **Wokwi**) виконано повний цикл розробки вбудованого реєстратора інцидентів на базі **STM32C031C6 (NUCLEO-C031C6)**:

1. Підготовлено робоче середовище (Git, Docker Desktop, STM32CubeMX, VS Code + Wokwi) та ізольований Docker-образ із крос-компілятором `arm-none-eabi-gcc`.
2. Згенеровано HAL-скелет у STM32CubeMX (48 МГц, `USART2`, `I2C1` на `PB8/PB9`, `ADC1` на `PA0`, `GPIO`) і налаштовано кореневу обгортку `Makefile`.
3. Виконано поетапний апаратний bring-up усіх інтерфейсів і датчиків у Wokwi (`v0.1-bringup`).
4. Реалізовано модульну архітектуру прошивки (`i2c_bus`, `ssd1306`, `recorder`, `cli`), проведено інтеграційне тестування та верифікацію сигналів логічним аналізатором (`v1.0`).

![Запущене середовище Docker Desktop](screenshots/00_docker_desktop.png)

## 2. Архітектура прошивки та використання пам'яті
Прикладну логіку винесено в окремі модулі у `firmware/Core/`:
- `i2c_bus.c/.h` — обгортка `I2C1` із відновленням периферії при зависанні прапорців.
- `ssd1306.c/.h` — текстовий драйвер OLED (шрифт 5×7, 21 символ/рядок) із порядковим кешуванням.
- `recorder.c/.h` — скінченний автомат (`DISARMED` → `ARMED` → `ALERT`), антибрязкіт кнопки, автокалібрування, детекція `SHOCK`/`LIGHT`/`BOTH` і кільцевий буфер на 16 подій.
- `cli.c/.h` — неблокуючий парсер команд по `USART2` з ехо-виведенням, валідацією діапазонів і підтримкою `Backspace`.

**Результати збірки (`arm-none-eabi-size`, `-Og`, `0 warnings`):**
- **Flash (`text + data`):** `18 832 + 112 = 18 944` байт (**57.8%** із 32 КБ)
- **RAM (`data + bss`):** `112 + 2 104 = 2 216` байт (**18.0%** із 12 КБ)

## 3. Аналіз 5 реальних технічних проблем та їх вирішення

### Проблема 1. Блокування `USART2` у STM32CubeMX через BSP-призначення пінів
- **Симптом:** при створенні проєкту для `NUCLEO-C031C6` режим `USART2` залишався у стані `Disable`, а піни `PA2` та `PA3` були зафіксовані як `[VCP_TX]` та `[VCP_RX]` (фіолетова індикація BSP).
- **Причина:** ініціалізація периферії за шаблоном плати зарезервувала піни під віртуальний COM-порт BSP замість прямого керування HAL `USART2`.
- **Рішення:** очищено конфліктні BSP-призначення пінів, після чого `USART2` переведено в режим `Asynchronous` на `PA2`/`PA3` (коміт [`b7f0ea2`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/b7f0ea2)).

![Конфлікт пінів PA2/PA3 для USART2 у STM32CubeMX](screenshots/err_01_usart2_bsp_lock.png)

---

### Проблема 2. Помилка `Baud Rate 115200 Bits/s` у `USART2` через налаштування тактування
- **Симптом:** після активації `USART2` у режимі `Asynchronous` параметр `Baud Rate = 115200 Bits/s` підсвічувався червоним значком помилки.
- **Причина:** початкове дерево тактування не забезпечувало коректної частоти шини `PCLK` / `USART` для заданого дільника швидкості.
- **Рішення:** у `Clock Configuration` джерело `HSI48 RC (48 MHz)` напряму подано на `System Clock Mux` (`SYSCLK = HCLK = PCLK = 48 MHz`), після чого помилка зникла й `USART2` отримав статус валідної конфігурації (коміт [`b7f0ea2`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/b7f0ea2)).

![Помилка Baud Rate у USART2](screenshots/err_02_baudrate_error.png)

![Налаштування System Clock Mux на 48 МГц](screenshots/err_02_fix_clock_48mhz.png)

![Валідація USART2 після виправлення тактування](screenshots/err_02_fix_usart2_ok.png)

---

### Проблема 3. Зависання шини `I2C1` (`BUSY/TXIS`) та повільне оновлення `SSD1306` (~3.3 с)
- **Симптом:** після ввімкнення `I2C1` на `PB8/PB9` (коміт [`52a7ddc`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/52a7ddc)) частина транзакцій у симуляторі зависала, а початкова ініціалізація й заповнення екрана `SSD1306` тривали понад 3.3 с.
- **Причина:** у симуляторі після транзакцій залишалися активними прапорці `I2C_ISR_BUSY`/`TXIS`, а велика пауза між байтами (`1500` ітерацій) разом із повною перерисовкою дисплея в кожному циклі перевантажувала шину.
- **Рішення:** реалізовано `i2c_bus_prepare()` із програмним скидом `I2C_CR1_PE` перед стартом, скорочено `delay_i2c_byte()` до `300` ітерацій (старт прискорився до `761 мс`) і додано кеш рядків `line_cache[8]` у `ssd1306.c` (коміти [`0e43ad5`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/0e43ad5), [`411cc23`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/411cc23)).

![Початковий стан I2C1 у firmware.ioc до налаштування PB8/PB9](screenshots/err_03_i2c1_disabled.png)

---

### Проблема 4. Помилки збірки та лінкування у `firmware/Makefile`
- **Симптом:** під час підключення модулів `recorder.c` і `cli.c` збірка в Docker падала з помилками `Makefile:43: *** missing separator.`, а згодом — `multiple definition of 'rec_init'` та `undefined reference to 'cli_init'`.
- **Причина:** у списку `C_SOURCES` був відсутній коректний перенос рядка `\` без хвостового пробілу, файл `Core/Src/recorder.c` потрапив до списку двічі, а `Core/Src/cli.c` не був доданий.
- **Рішення:** виправлено форматування `C_SOURCES`, видалено дублікат `recorder.c` та додано `Core/Src/cli.c`, після чого лінкування `firmware.elf` пройшло успішно (коміт [`5014778`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/5014778)).

---

### Проблема 5. Блокування прийому `USART2`, відсутність еха в терміналі та `-Wformat-truncation`
- **Симптом:** `HAL_Delay(200)` блокував опитування `USART2` (ризик втрати символів/переповнення `ORE`), у `Wokwi Terminal` не відображалися символи під час набору, а GCC видавав попередження `-Wformat-truncation` на `snprintf` у `cli_exec()`.
- **Причина:** блокуюча затримка в `while (1)`, вимкнене локальне ехо у терміналі Wokwi та недостатній розмір буфера `out[128]` для трирядкового виводу `status`.
- **Рішення:** головний цикл переведено на неблокуючий інтервал `HAL_GetTick() >= 200U`, у `cli_poll()` додано очищення прапорців `ORE`/`FE`, ехо символів і `Backspace` (`\b \b`), а буфер розширено до `out[192]` (`0 warnings`, коміт [`5014778`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/5014778)).

## 4. Історія розробки та ключові комміти (Git)

| Етап / Тег | Комміт | Опис змін |
| :--- | :--- | :--- |
| Інфраструктура збірки | [`b9b524f`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/b9b524f) | Кросплатформний кореневий `Makefile` для Docker |
| HAL-скелет CubeMX | [`b7f0ea2`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/b7f0ea2) | Генерація коду STM32CubeMX для `NUCLEO-C031C6` (`USART2`) |
| Wokwi + UART bring-up | [`bd3e90e`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/bd3e90e) | Конфігурація `wokwi.toml` і перевірка `USART2` |
| Периферія в CubeMX | [`52a7ddc`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/52a7ddc) | Ввімкнення `I2C1` (`PB8/PB9`), `ADC1` (`PA0`) та `GPIO` |
| Повний bring-up (`v0.1-bringup`) | [`0e43ad5`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/0e43ad5) / [`2482443`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/2482443) | Повна схема Wokwi, верифікація `MPU6050`, `SSD1306`, `LDR`, злиття в `main` |
| Драйвери I2C та OLED | [`411cc23`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/411cc23) | Модулі `i2c_bus` та кешований текстовий драйвер `ssd1306` |
| Кінцевий автомат (FSM) | [`145ee4a`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/145ee4a) | Модуль `recorder` (`DISARMED`/`ARMED`/`ALERT`, кільцевий буфер) |
| Інтерактивний CLI (`v1.0`) | [`5014778`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/5014778) / [`e484d5d`](https://github.com/ArtemRyabets/stm32-incident-recorder/commit/e484d5d) | Неблокуючий `USART2` CLI з ехом, `0 warnings`, злиття в `main` |

## 5. Верифікація системи

### 5.1. Конфігурація мікроконтролера та bring-up периферії
![Pinout та GPIO у STM32CubeMX](screenshots/02_cubemx_pinout_gpio.png)
![Тактування 48 МГц у STM32CubeMX](screenshots/03_cubemx_clock_48mhz.png)
![Bring-up USART2](screenshots/01_uart_bringup.png)
![Апаратний bring-up OLED та датчиків](screenshots/04_hw_bringup_oled_sensors.png)

### 5.2. Тестування FSM та команд `USART2` CLI
Підтверджено повний цикл роботи: `help`, `status`, зміна порога `set light 150`, постановка на охорону `arm`, спрацювання `[ALERT #1] TRIG=LIGHT` (`LDR` змінився з `1001` до `1179`), підтвердження `ack`, вивантаження `log`, обробка невідомої команди, `clear` та `disarm`.

![Перевірка команд CLI у Wokwi Terminal](screenshots/05_cli_test.png)

### 5.3. Осцилограми логічного аналізатора (`wokwi.vcd`)
Зафіксовано стартову ініціалізацію `SSD1306` на лініях `I2C1` (`D0`/`D1`), виведення `[BOOT]` по `USART2` (`D2`, `~0.76 с`) та стабільні короткі цикли опитування `MPU6050` із періодом `200 мс` без зайвої перерисовки дисплея завдяки кешуванню рядків.

![Осцилограми логічного аналізатора Wokwi](screenshots/06_logic_analyzer.png)