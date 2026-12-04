# Архітектура програмного проєкту — STM32 Incident Recorder

Прошивку організовано за **шаруватою архітектурою** (Layered Architecture) із жорстким розділенням апаратно-залежного та апаратно-незалежного коду. Це дає змогу виконувати драйвери сенсорів і бізнес-логіку на хості (`x86_64`) у юніт-тестах без плати та переносити проєкт на інший МК заміною лише шару `Platform/`.

---

## 1. Структура каталогів і відповідальності шарів

| Шар | Каталог | Файли | Відповідальність | Дозволені залежності (`#include`) |
| :--- | :--- | :--- | :--- | :--- |
| **App** | `firmware/App/` | `recorder.c/.h`, `cli.c/.h`, `selftest.c/.h` | Скінченний автомат охорони (`DISARMED`/`ARMED`/`ALERT`), кільцевий журнал, парсер CLI, самоперевірка (`selftest`) і діагностика (`diag nack`) | Стандартна бібліотека C, `Devices/`, `App/` (**без HAL і Platform**) |
| **Devices** | `firmware/Devices/` | `bus_if.h`, `mpu6050.c/.h`, `ssd1306.c/.h`, `ldr.c/.h` | Платформо-незалежні драйвери периферійних пристроїв (парсинг байтів, перерахунок у $mg$/мВ/%, порядковий кеш OLED) | Стандартна бібліотека C, `bus_if.h` (**без HAL, Platform і App**) |
| **Platform** | `firmware/Platform/` | `board_pins.h`, `platform_i2c.c/.h`, `platform_io.c/.h` | Єдине місце знання про плату (піни, I2C-адреси), HAL-реалізація інтерфейсів `i2c_bus_t`, `adc_if_t`, `uart_io_t`, відновлення I2C1, маркер `DBG_ADC` (`PA8`) | `Drivers/`, `Core/Inc/main.h`, `Devices/Inc/bus_if.h` (**без App**) |
| **Core** | `firmware/Core/` | `main.c`, `stm32c0xx_hal_msp.c`, `stm32c0xx_it.c`, `stm32c0xx_hal_conf.h` | Код, згенерований STM32CubeMX (тактування, `MX_*_Init`, IRQ), та мінімальний «клей» у секціях `USER CODE` у `main.c` | Усі шари для початкового зв’язування (`bind`) |
| **Drivers** | `firmware/Drivers/` | `CMSIS/`, `STM32C0xx_HAL_Driver/` | Вендорський код ST (не редагується вручну) | Лише внутрішні заголовки `Drivers/` |
| **Tests** | `tests/` | `test_*.c`, `fakes/`, `unity/` | Хостові юніт-тести для `Devices/` та `App/`, збираються хостовим `gcc` із `gcov` | `Devices/`, `App/`, `tests/fakes/`, Unity |

---

## 2. Component Diagram

```mermaid
flowchart TB
    subgraph Core["Core (CubeMX glue: main.c)"]
        MAIN["main.c<br/>wiring & 200 ms loop"]
    end

    subgraph App["App Layer (HAL-free)"]
        REC["recorder<br/>FSM + 16-event ring buffer"]
        CLI["cli<br/>non-blocking parser"]
        ST["selftest<br/>1g / ACK / ADC check + diag nack"]
    end

    subgraph Devices["Devices Layer (HAL-free)"]
        BUSIF["bus_if.h<br/>i2c_bus_t / adc_if_t / uart_io_t"]
        MPU["mpu6050<br/>WHO_AM_I, raw -> mg"]
        OLED["ssd1306<br/>5x7 font + line_cache"]
        LDR["ldr<br/>raw -> mV / %"]
    end

    subgraph Platform["Platform Layer (Board & HAL adapter)"]
        PINS["board_pins.h<br/>PA5..PA8, 0x68, 0x3C"]
        PI2C["platform_i2c<br/>I2C1 + BUSY/TXIS recovery"]
        PIO["platform_io<br/>ADC1+DBG_ADC, USART2, GPIO, tick"]
    end

    subgraph Drivers["Drivers Layer (ST Vendor)"]
        HAL["STM32C0xx HAL + CMSIS"]
    end

    MAIN --> REC & CLI & ST & PI2C & PIO & MPU & OLED & LDR
    CLI --> REC & BUSIF
    ST --> MPU & OLED & LDR & BUSIF
    MPU --> BUSIF
    OLED --> BUSIF
    LDR --> BUSIF
    PI2C -. implements .-> BUSIF
    PIO -. implements .-> BUSIF
    PIO --> PINS
    PI2C --> HAL
    PIO --> HAL
```

---

## 3. Механізм абстракції шин і автоперевірка залежностей

1. **Інтерфейси шин (`Devices/Inc/bus_if.h`):** кожен драйвер приймає вказівник на структуру функцій (`i2c_bus_t`, `adc_if_t`, `uart_io_t`) із полем `void *ctx`. У прошивці `main.c` прив’язує їх до `hi2c1`, `hadc1`, `huart2` через `platform_*_bind()`, а в хостових тестах підставляються `fake`/`mock`-реалізації.
2. **Автоматична перевірка правил залежностей (`scripts/check_deps.py`):** запускається командою `make check-deps` і в GitHub Actions CI. Скрипт парсить усі `#include` у `Devices/`, `App/` та `Platform/` і повертає ненульовий код виходу, якщо:
   - `Devices/` або `App/` підключають будь-який заголовок HAL/CMSIS/Platform (`stm32*`, `main.h`, `platform_*`, `board_pins.h`);
   - `Devices/` або `Platform/` залежать від заголовків `App/`.
3. **Строгі попередження лише для власного коду:** у `firmware/Makefile` прапорці `-Wall -Wextra` додаються цілеспрямовано до `USER_OBJECTS` (`Platform/`, `Devices/`, `App/`), не зачіпаючи вендорські `Drivers/`.
4. **Безпечна перегенерація STM32CubeMX:** уся логіка винесена за межі `Core/`; у `Core/Src/main.c` редагуються лише захищені блоки `USER CODE BEGIN/END` (`Includes`, `PV`, `0`, `2`, `WHILE/3`), тому повторна генерація з `firmware.ioc` не знищує код продукту.

---

## 4. Аудит підключених модулів HAL (`firmware/Core/Inc/stm32c0xx_hal_conf.h`)

| Макрос у `stm32c0xx_hal_conf.h` | Стан | Обґрунтування |
| :--- | :---: | :--- |
| `HAL_MODULE_ENABLED`, `HAL_CORTEX_MODULE_ENABLED`, `HAL_RCC_MODULE_ENABLED`, `HAL_FLASH_MODULE_ENABLED`, `HAL_PWR_MODULE_ENABLED` | Увімкнено | Обов’язкове ядро HAL: запуск МК, тактування `HSI48` (48 МГц), `SysTick` (`HAL_GetTick`), налаштування wait-states Flash |
| `HAL_GPIO_MODULE_ENABLED`, `HAL_EXTI_MODULE_ENABLED` | Увімкнено | Керування `LED_ARM` (`PA5`), `LED_ALERT` (`PA6`), `DBG_ADC` (`PA8`), читання `BTN_ACTION` (`PA7`), налаштування AF-пінів |
| `HAL_I2C_MODULE_ENABLED` | Увімкнено | Шина `I2C1` (`PB8/PB9`) для `MPU6050` (`0x68`) та `SSD1306` (`0x3C`) |
| `HAL_ADC_MODULE_ENABLED` | Увімкнено | `ADC1_IN0` (`PA0`) для фоторезистора `LDR` |
| `HAL_UART_MODULE_ENABLED` | Увімкнено | `USART2` (`PA2/PA3`, 115200 8N1) для логування, `selftest` і CLI |
| `HAL_DMA_MODULE_ENABLED` | Увімкнено | Залежність заголовків драйверів `HAL_UART`/`HAL_I2C`/`HAL_ADC` (поля `hdmatx`/`hdmarx` у хендлах) |
| `HAL_TIM`, `HAL_SPI`, `HAL_RTC`, `HAL_IWDG`, `HAL_WWDG`, `HAL_CRC`, `HAL_I2S`, `HAL_SMBUS`, `HAL_USART` | Вимкнено | Не використовуються у проєкті; відповідні `*.c` від CubeMX компілюються у порожні об’єктні файли |

---

## 5. Версії сторонніх бібліотек

Усі сторонні бібліотеки зберігаються в репозиторії (vendoring) із записом версії поруч, тому збірка через рік дасть той самий результат без доступу до мережі.

| Бібліотека | Версія | Де зафіксовано | Джерело |
| :--- | :--- | :--- | :--- |
| `STM32C0xx_HAL_Driver` | V1.4.1 | `firmware/Drivers/VERSION.txt`, макрос `__STM32C0xx_HAL_VERSION` у `stm32c0xx_hal.c` | STM32Cube FW_C0 V1.4.1 (`firmware.ioc`: `ProjectManager.FirmwarePackage`), STM32CubeMX 6.19.0 |
| CMSIS Device `STM32C0xx` | V1.4.1 | `firmware/Drivers/VERSION.txt`, макрос `__STM32C0_CMSIS_VERSION` у `stm32c0xx.h` | STM32Cube FW_C0 V1.4.1 |
| CMSIS Core(M) | V5.6 (`core_cm0plus.h` V5.0.9) | `firmware/Drivers/VERSION.txt`, `cmsis_version.h` | STM32Cube FW_C0 V1.4.1 |
| Unity | v2.6.0 | `tests/unity/VERSION.txt` | ThrowTheSwitch/Unity, тег `v2.6.0` |

Інструментарій збірки фіксується Docker-образом `docker/Dockerfile` (`ubuntu:22.04`, пакети `gcc-arm-none-eabi`, `gcc`, `sigrok-cli`, `python3` з репозиторію цього релізу Ubuntu).
