#include "unity.h"
#include "fake_bus.h"
#include "mpu6050.h"
#include "ssd1306.h"
#include "ldr.h"
#include <string.h>

void test_mpu6050_init_verifies_exact_bus_sequence(void)
{
    fake_i2c_t f;
    i2c_bus_t bus;
    mpu6050_t dev;
    uint8_t id = 0U;

    fake_i2c_reset(&f, &bus);
    f.regs[MPU6050_REG_WHO_AM_I] = MPU6050_WHO_AM_I_EXPECTED;

    TEST_ASSERT_EQUAL_INT(BUS_OK, mpu6050_init(&dev, &bus, MPU6050_I2C_ADDR_DEFAULT, &id));
    TEST_ASSERT_EQUAL_HEX8(0x68U, id);
    TEST_ASSERT_EQUAL_UINT32(3U, f.tx_count);

    TEST_ASSERT_EQUAL_INT(I2C_OP_MEM_READ, f.log[0].op);
    TEST_ASSERT_EQUAL_HEX8(MPU6050_REG_WHO_AM_I, f.log[0].reg);

    TEST_ASSERT_EQUAL_INT(I2C_OP_MEM_WRITE, f.log[1].op);
    TEST_ASSERT_EQUAL_HEX8(MPU6050_REG_PWR_MGMT_1, f.log[1].reg);
    TEST_ASSERT_EQUAL_HEX8(0x00U, f.log[1].first_byte);

    TEST_ASSERT_EQUAL_INT(I2C_OP_MEM_WRITE, f.log[2].op);
    TEST_ASSERT_EQUAL_HEX8(MPU6050_REG_ACCEL_CONFIG, f.log[2].reg);
    TEST_ASSERT_EQUAL_HEX8(0x00U, f.log[2].first_byte);
}

void test_mpu6050_handles_nack_timeout_and_wrong_id(void)
{
    fake_i2c_t f;
    i2c_bus_t bus;
    mpu6050_t dev;
    uint8_t id = 0U;

    fake_i2c_reset(&f, &bus);
    f.nack_addr7 = MPU6050_I2C_ADDR_DEFAULT;
    TEST_ASSERT_EQUAL_INT(BUS_ERR_NACK, mpu6050_init(&dev, &bus, MPU6050_I2C_ADDR_DEFAULT, &id));

    fake_i2c_reset(&f, &bus);
    f.force_status = BUS_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL_INT(BUS_ERR_TIMEOUT, mpu6050_init(&dev, &bus, MPU6050_I2C_ADDR_DEFAULT, &id));

    fake_i2c_reset(&f, &bus);
    f.regs[MPU6050_REG_WHO_AM_I] = 0x55U;
    TEST_ASSERT_EQUAL_INT(BUS_ERR_IO, mpu6050_init(&dev, &bus, MPU6050_I2C_ADDR_DEFAULT, &id));
    TEST_ASSERT_EQUAL_HEX8(0x55U, id);
    TEST_ASSERT_EQUAL_UINT32(1U, f.tx_count);
}

void test_mpu6050_raw_parsing_and_mg_conversion(void)
{
    /* 6 bytes: ax = 0 (0x0000), ay = -16384 (0xC000 -> -1g), az = +16384 (0x4000 -> +1g) */
    const uint8_t bytes[6] = {0x00U, 0x00U, 0xC0U, 0x00U, 0x40U, 0x00U};
    mpu6050_raw_t raw;
    mpu6050_mg_t mg;

    mpu6050_parse_raw_bytes(bytes, &raw);
    TEST_ASSERT_EQUAL_INT16(0, raw.ax);
    TEST_ASSERT_EQUAL_INT16(-16384, raw.ay);
    TEST_ASSERT_EQUAL_INT16(16384, raw.az);

    mpu6050_raw_to_mg(&raw, &mg);
    TEST_ASSERT_EQUAL_INT32(0, mg.ax_mg);
    TEST_ASSERT_EQUAL_INT32(-1000, mg.ay_mg);
    TEST_ASSERT_EQUAL_INT32(1000, mg.az_mg);
    TEST_ASSERT_UINT32_WITHIN(2U, 1414U, mg.mag_mg);

    /* Resting 1g on Z axis */
    mpu6050_raw_t rest = {0, 0, 16384};
    mpu6050_raw_to_mg(&rest, &mg);
    TEST_ASSERT_EQUAL_UINT32(1000U, mg.mag_mg);

    /* Captured I2C1 burst read 0x3B..0x40 (i2c_selftest_decoded.txt [2337..2347]) */
    const uint8_t captured_burst[6] = {0x00U, 0x00U, 0x00U, 0x00U, 0x40U, 0x00U};
    mpu6050_raw_t captured_raw;
    mpu6050_mg_t captured_mg;
    mpu6050_parse_raw_bytes(captured_burst, &captured_raw);
    TEST_ASSERT_EQUAL_INT16(0, captured_raw.ax);
    TEST_ASSERT_EQUAL_INT16(0, captured_raw.ay);
    TEST_ASSERT_EQUAL_INT16(16384, captured_raw.az);
    mpu6050_raw_to_mg(&captured_raw, &captured_mg);
    TEST_ASSERT_EQUAL_INT32(0, captured_mg.ax_mg);
    TEST_ASSERT_EQUAL_INT32(0, captured_mg.ay_mg);
    TEST_ASSERT_EQUAL_INT32(1000, captured_mg.az_mg);
    TEST_ASSERT_EQUAL_UINT32(1000U, captured_mg.mag_mg);
}

void test_ssd1306_init_probe_and_line_cache(void)
{
    fake_i2c_t f;
    i2c_bus_t bus;
    ssd1306_t oled;

    fake_i2c_reset(&f, &bus);
    TEST_ASSERT_EQUAL_INT(BUS_OK, ssd1306_init(&oled, &bus, SSD1306_I2C_ADDR_DEFAULT));
    /* 1 init sequence + 8 pages * (set_page_window + blank) = 17 writes */
    TEST_ASSERT_EQUAL_UINT32(17U, f.tx_count);
    TEST_ASSERT_EQUAL_HEX8(0x00U, f.log[0].first_byte);

    uint32_t before = f.tx_count;
    TEST_ASSERT_EQUAL_INT(BUS_OK, ssd1306_draw_line(&oled, 2U, "ST:ARMED EV:1"));
    TEST_ASSERT_EQUAL_UINT32(before + 2U, f.tx_count);

    /* Identical text must hit line_cache and emit 0 I2C writes */
    TEST_ASSERT_EQUAL_INT(BUS_OK, ssd1306_draw_line(&oled, 2U, "ST:ARMED EV:1"));
    TEST_ASSERT_EQUAL_UINT32(before + 2U, f.tx_count);

    /* Changed text must redraw */
    TEST_ASSERT_EQUAL_INT(BUS_OK, ssd1306_draw_line(&oled, 2U, "ST:ALERT EV:2"));
    TEST_ASSERT_EQUAL_UINT32(before + 4U, f.tx_count);

    /* Invalid page rejected */
    TEST_ASSERT_EQUAL_INT(BUS_ERR_PARAM, ssd1306_draw_line(&oled, 8U, "OOB"));

    /* Probe OK and NACK */
    TEST_ASSERT_EQUAL_INT(BUS_OK, ssd1306_probe(&oled));
    f.nack_addr7 = SSD1306_I2C_ADDR_DEFAULT;
    TEST_ASSERT_EQUAL_INT(BUS_ERR_NACK, ssd1306_probe(&oled));
}

void test_ldr_conversions_and_error_paths(void)
{
    fake_adc_t f;
    adc_if_t adc;
    ldr_t ldr;
    uint16_t raw = 0U;

    fake_adc_reset(&f, &adc, 1001U);
    TEST_ASSERT_EQUAL_INT(BUS_OK, ldr_init(&ldr, &adc, LDR_DEFAULT_VREF_MV));
    TEST_ASSERT_EQUAL_INT(BUS_OK, ldr_read_raw(&ldr, &raw));
    TEST_ASSERT_EQUAL_UINT16(1001U, raw);
    TEST_ASSERT_EQUAL_UINT16(806U, ldr_raw_to_mv(&ldr, raw));
    TEST_ASSERT_EQUAL_UINT8(24U, ldr_raw_to_percent(raw));

    /* Boundary clamping above 12-bit max */
    f.raw_value = 5000U;
    TEST_ASSERT_EQUAL_INT(BUS_OK, ldr_read_raw(&ldr, &raw));
    TEST_ASSERT_EQUAL_UINT16(4095U, raw);
    TEST_ASSERT_EQUAL_UINT16(3300U, ldr_raw_to_mv(&ldr, raw));
    TEST_ASSERT_EQUAL_UINT8(100U, ldr_raw_to_percent(raw));

    /* Timeout propagation */
    f.status = BUS_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL_INT(BUS_ERR_TIMEOUT, ldr_read_raw(&ldr, &raw));
}