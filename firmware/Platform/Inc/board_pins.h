#ifndef PLATFORM_BOARD_PINS_H_
#define PLATFORM_BOARD_PINS_H_

#include "main.h"

#define BOARD_LED_ARM_PORT LED_ARM_GPIO_Port
#define BOARD_LED_ARM_PIN LED_ARM_Pin

#define BOARD_LED_ALERT_PORT LED_ALERT_GPIO_Port
#define BOARD_LED_ALERT_PIN LED_ALERT_Pin

#define BOARD_BTN_ACTION_PORT BTN_ACTION_GPIO_Port
#define BOARD_BTN_ACTION_PIN BTN_ACTION_Pin

#define BOARD_DBG_ADC_PORT GPIOA
#define BOARD_DBG_ADC_PIN GPIO_PIN_8

/* ЛР3, методичка §5.3: службовий пін вимірювання — високий рівень на час тіку T3..T8.
 * PB4 вільний; цифровий пін, бо аналоговий PA4 (A2) у Wokwi не транслювався
 * на логічний аналізатор (docs/pinout.md). */
#define BOARD_PROBE_TICK_PORT GPIOB
#define BOARD_PROBE_TICK_PIN GPIO_PIN_4

#define BOARD_MPU6050_ADDR7 0x68U
#define BOARD_SSD1306_ADDR7 0x3CU
#define BOARD_NACK_TEST_ADDR7 0x69U

#endif /* PLATFORM_BOARD_PINS_H_ */