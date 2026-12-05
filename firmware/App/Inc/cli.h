#ifndef APP_CLI_H_
#define APP_CLI_H_

#include <stdint.h>
#include "bus_if.h"
#include "recorder.h"

#define CLI_BUF_SIZE 64U

typedef struct
{
  void *ctx;
  void (*on_selftest)(void *ctx);
  void (*on_diag_nack)(void *ctx);
  void (*on_stats)(void *ctx, uint8_t reset);
  uint8_t (*on_command)(void *ctx, const char *cmd);
  /* ЛР4: захоплення (take = 1) і звільнення (take = 0) доступу до Recorder на час
   * команд, що читають або змінюють автомат. NULL — без блокування (ЛР3, тести). */
  void (*lock)(void *ctx, uint8_t take);
} CliCallbacks;

typedef struct
{
  const uart_io_t *io;
  CliCallbacks cb;
  char buf[CLI_BUF_SIZE];
  uint8_t len;
} Cli;

void cli_init(Cli *c, const uart_io_t *io, const CliCallbacks *cb);
uint32_t cli_poll(Cli *c, Recorder *rec, uint32_t now_ms,
                  int16_t ax, int16_t ay, int16_t az, uint16_t ldr);

#endif /* APP_CLI_H_ */