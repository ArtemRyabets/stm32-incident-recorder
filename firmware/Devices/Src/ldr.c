#include "ldr.h"
#include <stddef.h>

bus_status_t ldr_init(ldr_t *dev, const adc_if_t *adc, uint16_t vref_mv)
{
  if (dev == NULL || adc == NULL || adc->read_raw == NULL || vref_mv == 0U)
  {
    return BUS_ERR_PARAM;
  }
  dev->adc = adc;
  dev->vref_mv = vref_mv;
  return BUS_OK;
}

bus_status_t ldr_read_raw(const ldr_t *dev, uint16_t *out_raw)
{
  if (dev == NULL || dev->adc == NULL || dev->adc->read_raw == NULL || out_raw == NULL)
  {
    return BUS_ERR_PARAM;
  }
  uint16_t val = 0U;
  bus_status_t st = dev->adc->read_raw(dev->adc->ctx, &val);
  if (st != BUS_OK)
  {
    return st;
  }
  if (val > LDR_ADC_MAX_RAW)
  {
    val = LDR_ADC_MAX_RAW;
  }
  *out_raw = val;
  return BUS_OK;
}

uint16_t ldr_raw_to_mv(const ldr_t *dev, uint16_t raw)
{
  if (dev == NULL)
  {
    return 0U;
  }
  if (raw > LDR_ADC_MAX_RAW)
  {
    raw = LDR_ADC_MAX_RAW;
  }
  return (uint16_t)(((uint32_t)raw * (uint32_t)dev->vref_mv) / LDR_ADC_MAX_RAW);
}

uint8_t ldr_raw_to_percent(uint16_t raw)
{
  if (raw > LDR_ADC_MAX_RAW)
  {
    raw = LDR_ADC_MAX_RAW;
  }
  return (uint8_t)(((uint32_t)raw * 100U) / LDR_ADC_MAX_RAW);
}