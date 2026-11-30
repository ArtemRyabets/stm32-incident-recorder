#ifndef INC_CLI_H_
#define INC_CLI_H_

#include "stm32c0xx_hal.h"
#include "recorder.h"
#include <stdint.h>

#define CLI_BUF_SIZE 64U

typedef struct {
  UART_HandleTypeDef *huart;
  char buf[CLI_BUF_SIZE];
  uint8_t len;
} Cli;

void cli_init(Cli *c, UART_HandleTypeDef *huart);
void cli_poll(Cli *c, Recorder *rec,
              int16_t ax, int16_t ay, int16_t az, uint16_t ldr);

#endif /* INC_CLI_H_ */