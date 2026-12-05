#ifndef DEVICES_SSD1306_H_
#define DEVICES_SSD1306_H_

#include <stdint.h>
#include "bus_if.h"

#define SSD1306_I2C_ADDR_DEFAULT 0x3CU
#define SSD1306_MAX_COLS         21U
#define SSD1306_PAGES            8U

typedef struct {
  const i2c_bus_t *bus;
  uint8_t addr7;
  char line_cache[SSD1306_PAGES][SSD1306_MAX_COLS + 1U];
  uint8_t cache_valid[SSD1306_PAGES];
} ssd1306_t;

bus_status_t ssd1306_init(ssd1306_t *dev, const i2c_bus_t *bus, uint8_t addr7);
bus_status_t ssd1306_probe(const ssd1306_t *dev);
bus_status_t ssd1306_clear(ssd1306_t *dev);
bus_status_t ssd1306_draw_line(ssd1306_t *dev, uint8_t page, const char *text);
void ssd1306_render_row_buf(const char *text, uint8_t out_buf[128]);

#endif /* DEVICES_SSD1306_H_ */