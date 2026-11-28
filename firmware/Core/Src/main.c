/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : Main program body
 ******************************************************************************
 * @attention
 *
 * Copyright (c) 2026 STMicroelectronics.
 * All rights reserved.
 *
 * This software is licensed under terms that can be found in the LICENSE file
 * in the root directory of this software component.
 * If no LICENSE file comes with this software, it is provided AS-IS.
 *
 ******************************************************************************
 */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;

I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
#define SSD1306_I2C_ADDR       (0x3CU << 1)
#define MPU6050_I2C_ADDR       (0x68U << 1)
#define MPU6050_REG_PWR_MGMT_1 0x6BU
#define MPU6050_REG_ACCEL_XOUT 0x3BU
#define MPU6050_REG_WHO_AM_I   0x75U

static void uart_print(const char *str)
{
  HAL_UART_Transmit(&huart2, (uint8_t *)str, (uint16_t)strlen(str), 100);
}

static uint16_t read_ldr_adc(void)
{
  uint16_t val = 0;
  if (HAL_ADC_Start(&hadc1) == HAL_OK)
  {
    if (HAL_ADC_PollForConversion(&hadc1, 50) == HAL_OK)
    {
      val = (uint16_t)HAL_ADC_GetValue(&hadc1);
    }
    HAL_ADC_Stop(&hadc1);
  }
  return val;
}

static void i2c1_prepare(void)
{
  if (hi2c1.Instance->ISR & (I2C_ISR_BUSY | I2C_ISR_TXIS))
  {
    CLEAR_BIT(hi2c1.Instance->CR1, I2C_CR1_PE);
    for (volatile int i = 0; i < 20; i++)
    {
      __NOP();
    }
    SET_BIT(hi2c1.Instance->CR1, I2C_CR1_PE);
  }
}

static void delay_i2c_byte(void)
{
  for (volatile uint32_t i = 0; i < 1500U; i++)
  {
    __NOP();
  }
}

static HAL_StatusTypeDef i2c1_write(uint16_t dev_addr, const uint8_t *buf, uint16_t len)
{
  if (len == 0U || len > 255U)
  {
    return HAL_ERROR;
  }

  i2c1_prepare();
  hi2c1.Instance->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF;
  hi2c1.Instance->CR2 = ((uint32_t)dev_addr & I2C_CR2_SADD)
                      | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
                      | I2C_CR2_AUTOEND
                      | I2C_CR2_START;

  uint32_t t0 = HAL_GetTick();
  for (uint16_t i = 0; i < len; i++)
  {
    while ((hi2c1.Instance->ISR & (I2C_ISR_TXIS | I2C_ISR_NACKF)) == 0U)
    {
      if ((HAL_GetTick() - t0) > 100U)
      {
        return HAL_TIMEOUT;
      }
    }
    if (hi2c1.Instance->ISR & I2C_ISR_NACKF)
    {
      hi2c1.Instance->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
      return HAL_ERROR;
    }
    hi2c1.Instance->TXDR = buf[i];
    delay_i2c_byte();
  }

  while ((hi2c1.Instance->ISR & I2C_ISR_STOPF) == 0U)
  {
    if ((HAL_GetTick() - t0) > 100U)
    {
      return HAL_TIMEOUT;
    }
  }
  hi2c1.Instance->ICR = I2C_ICR_STOPCF;
  return HAL_OK;
}

static HAL_StatusTypeDef mpu_write_reg(uint8_t reg, uint8_t val)
{
  uint8_t buf[2] = { reg, val };
  return i2c1_write(MPU6050_I2C_ADDR, buf, 2);
}

static HAL_StatusTypeDef mpu_read_regs(uint8_t reg, uint8_t *dst, uint16_t len)
{
  HAL_StatusTypeDef st = i2c1_write(MPU6050_I2C_ADDR, &reg, 1);
  if (st != HAL_OK)
  {
    return st;
  }
  i2c1_prepare();
  return HAL_I2C_Master_Receive(&hi2c1, MPU6050_I2C_ADDR, dst, len, 100);
}

static HAL_StatusTypeDef ssd1306_test_draw(void)
{
  static const uint8_t init_cmds[] = {
    0x00,
    0xAE,
    0x20, 0x00,
    0x21, 0x00, 0x7F,
    0x22, 0x00, 0x07,
    0x8D, 0x14,
    0xAF
  };

  HAL_StatusTypeDef st = i2c1_write(SSD1306_I2C_ADDR, init_cmds, sizeof(init_cmds));
  if (st != HAL_OK)
  {
    return st;
  }

  uint8_t chunk[17];
  chunk[0] = 0x40;
  for (uint8_t page = 0; page < 8; page++)
  {
    uint8_t pattern = (page & 1U) ? 0x0FU : 0xF0U;
    memset(&chunk[1], pattern, 16);
    for (uint8_t col = 0; col < 8; col++)
    {
      st = i2c1_write(SSD1306_I2C_ADDR, chunk, sizeof(chunk));
      if (st != HAL_OK)
      {
        return st;
      }
    }
  }
  return HAL_OK;
}
/* USER CODE END 0 */

/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART2_UART_Init();
  MX_ADC1_Init();
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  char line[112];
  uart_print("\r\n=== STM32 Incident Recorder: Hardware Bring-up ===\r\n");

  i2c1_prepare();
  HAL_StatusTypeDef st_oled = HAL_I2C_IsDeviceReady(&hi2c1, SSD1306_I2C_ADDR, 2, 50);
  i2c1_prepare();
  HAL_StatusTypeDef st_imu = HAL_I2C_IsDeviceReady(&hi2c1, MPU6050_I2C_ADDR, 2, 50);
  snprintf(line, sizeof(line), "[t=%lu] I2C1 ready: OLED=%d IMU=%d\r\n",
           (unsigned long)HAL_GetTick(), (int)st_oled, (int)st_imu);
  uart_print(line);

  uint8_t who_am_i = 0;
  HAL_StatusTypeDef st_who = mpu_read_regs(MPU6050_REG_WHO_AM_I, &who_am_i, 1);
  HAL_StatusTypeDef st_wake = mpu_write_reg(MPU6050_REG_PWR_MGMT_1, 0x00);
  HAL_StatusTypeDef st_draw = ssd1306_test_draw();

  snprintf(line, sizeof(line), "[t=%lu] WHO=0x%02X(st=%d) WAKE(st=%d) OLED(st=%d) ISR=0x%lX\r\n",
           (unsigned long)HAL_GetTick(), who_am_i,
           (int)st_who, (int)st_wake, (int)st_draw,
           (unsigned long)hi2c1.Instance->ISR);
  uart_print(line);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    uint8_t btn_pressed = (HAL_GPIO_ReadPin(BTN_ACTION_GPIO_Port, BTN_ACTION_Pin) == GPIO_PIN_RESET) ? 1U : 0U;
    HAL_GPIO_TogglePin(LED_ARM_GPIO_Port, LED_ARM_Pin);
    HAL_GPIO_WritePin(LED_ALERT_GPIO_Port, LED_ALERT_Pin, btn_pressed ? GPIO_PIN_SET : GPIO_PIN_RESET);

    uint16_t ldr_raw = read_ldr_adc();

    uint8_t raw[6] = {0};
    int16_t ax = 0, ay = 0, az = 0;
    HAL_StatusTypeDef st_acc = mpu_read_regs(MPU6050_REG_ACCEL_XOUT, raw, 6);
    if (st_acc == HAL_OK)
    {
      ax = (int16_t)((raw[0] << 8) | raw[1]);
      ay = (int16_t)((raw[2] << 8) | raw[3]);
      az = (int16_t)((raw[4] << 8) | raw[5]);
    }

    snprintf(line, sizeof(line), "t=%lu | LDR=%u | BTN=%u | ACC=(%d,%d,%d) st=%d\r\n",
             (unsigned long)HAL_GetTick(),
             (unsigned int)ldr_raw,
             (unsigned int)btn_pressed,
             (int)ax, (int)ay, (int)az,
             (int)st_acc);
    uart_print(line);

    HAL_Delay(500);
  }
  /* USER CODE END 3 */
}

/**
 * @brief System Clock Configuration
 * @retval None
 */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_FLASH_SET_LATENCY(FLASH_LATENCY_1);

  /** Initializes the RCC Oscillators according to the specified parameters
   * in the RCC_OscInitTypeDef structure.
   */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSIDiv = RCC_HSI_DIV1;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
   */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_1) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
 * @brief ADC1 Initialization Function
 * @param None
 * @retval None
 */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
   */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.ScanConvMode = ADC_SCAN_SEQ_FIXED;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.LowPowerAutoPowerOff = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  hadc1.Init.DMAContinuousRequests = DISABLE;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc1.Init.SamplingTimeCommon1 = ADC_SAMPLETIME_1CYCLE_5;
  hadc1.Init.OversamplingMode = DISABLE;
  hadc1.Init.TriggerFrequencyMode = ADC_TRIGGER_FREQ_HIGH;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
   */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = ADC_RANK_CHANNEL_NUMBER;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */
}

/**
 * @brief I2C1 Initialization Function
 * @param None
 * @retval None
 */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x10805D88;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
   */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
   */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */
}

/**
 * @brief USART2 Initialization Function
 * @param None
 * @retval None
 */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  huart2.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart2.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart2.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */
}

/**
 * @brief GPIO Initialization Function
 * @param None
 * @retval None
 */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LED_ARM_Pin | LED_ALERT_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : LED_ARM_Pin LED_ALERT_Pin */
  GPIO_InitStruct.Pin = LED_ARM_Pin | LED_ALERT_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : BTN_ACTION_Pin */
  GPIO_InitStruct.Pin = BTN_ACTION_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(BTN_ACTION_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
 * @brief  This function is executed in case of error occurrence.
 * @retval None
 */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
 * @brief  Reports the name of the source file and the source line number
 *         where the assert_param error has occurred.
 * @param  file: pointer to the source file name
 * @param  line: assert_param error line source number
 * @retval None
 */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
