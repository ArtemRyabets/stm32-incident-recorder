#ifndef APP_CLI_H_
#define APP_CLI_H_

#include <stdint.h>
#include "bus_if.h"
#include "recorder.h"

#define CLI_BUF_SIZE 64U

typedef struct {
  void *ctx;
  void (*on_selftest)(void *ctx);
  void (*on_diag_nack)(void *ctx);
} CliCallbacks;

typedef struct {
  const uart_io_t *io;
  CliCallbacks cb;
  char buf[CLI_BUF_SIZE];
  uint8_t len;
} Cli;

void cli_init(Cli *c, const uart_io_t *io, const CliCallbacks *cb);
void cli_poll(Cli *c, Recorder *rec, uint32_t now_ms,
              int16_t ax, int16_t ay, int16_t az, uint16_t ldr);

#endif /* APP_CLI_H_ */