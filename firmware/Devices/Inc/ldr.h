#ifndef DEVICES_LDR_H_
#define DEVICES_LDR_H_

#include <stdint.h>
#include "bus_if.h"

#define LDR_ADC_MAX_RAW  4095U
#define LDR_DEFAULT_VREF_MV 3300U

typedef struct {
  const adc_if_t *adc;
  uint16_t vref_mv;
} ldr_t;

bus_status_t ldr_init(ldr_t *dev, const adc_if_t *adc, uint16_t vref_mv);
bus_status_t ldr_read_raw(const ldr_t *dev, uint16_t *out_raw);
uint16_t ldr_raw_to_mv(const ldr_t *dev, uint16_t raw);
uint8_t ldr_raw_to_percent(uint16_t raw);

#endif /* DEVICES_LDR_H_ */