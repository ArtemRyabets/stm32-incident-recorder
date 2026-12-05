#include "main.h"
#include "board_pins.h"
#include "platform_i2c.h"
#include "platform_io.h"
#include "platform_perf.h"
#include "platform_mem.h"
#include "mpu6050.h"
#include "ssd1306.h"
#include "bsp.h"
#include "app_ao.h"

ADC_HandleTypeDef  hadc1;
I2C_HandleTypeDef  hi2c1;
UART_HandleTypeDef huart2;

/* Static QP/C memory: event pools, subscriber table, AO queues & task stacks */
#ifdef APP_POOL_SMALL
#define POOL2_LEN 1U
#else
#define POOL2_LEN 8U
#endif

static QF_MPOOL_EL(SmallEvt)  l_smlPoolSto[18];
static QF_MPOOL_EL(BusReqEvt) l_medPoolSto[POOL2_LEN];
static QF_MPOOL_EL(LineEvt)   l_lrgPoolSto[10];
static QSubscrList            l_subscrSto[MAX_PUB_SIG];

static QEvtPtr l_busQSto[8];
static QEvtPtr l_ctrlQSto[8];
static QEvtPtr l_sensQSto[4];
static QEvtPtr l_conQSto[12];
static QEvtPtr l_hogQSto[4];
static QEvtPtr l_dispQSto[6]; /* 4 -> переповнення в S3 при частих натисканнях */

#ifdef APP_STACK_OVF
#define STK_HOG_WORDS 48U
#else
#define STK_HOG_WORDS 64U
#endif

static StackType_t l_busStk[112];   /* виміряно: використано 72 слова */
static StackType_t l_ctrlStk[224];  /* після ALERT і log при 192 словах лишалось 17 */
static StackType_t l_sensStk[112];  /* виміряно: використано 84 слова */
static StackType_t l_conStk[256];   /* 240 слів: запас 20 (selftest, stats) */
static StackType_t l_hogStk[STK_HOG_WORDS];
static StackType_t l_dispStk[192]; /* 128 слів -> FATAL stack overflow in Display (snprintf рядків OLED) */

void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);

int main(void) {
    platform_stack_paint();
    HAL_Init();
    SystemClock_Config();

    MX_GPIO_Init();
    MX_USART2_UART_Init();
    MX_ADC1_Init();
    MX_I2C1_Init();

    platform_perf_init();
    platform_io_init();
    bsp_hw_bind(&hi2c1, &hadc1, &huart2);

    /* One-time hardware init of MPU6050 & SSD1306 before scheduler start */
    i2c_bus_t init_i2c;
    mpu6050_t init_mpu;
    ssd1306_t init_oled;
    uint8_t mpu_id = 0U;
    platform_i2c_bind(&init_i2c, &hi2c1);
    (void)mpu6050_init(&init_mpu, &init_i2c, BOARD_MPU6050_ADDR7, &mpu_id);
    (void)ssd1306_init(&init_oled, &init_i2c, BOARD_SSD1306_ADDR7);

    /* QP/C initialization (all static) */
    QF_init();
    QF_poolInit(l_smlPoolSto, sizeof(l_smlPoolSto), sizeof(l_smlPoolSto[0]));
    QF_poolInit(l_medPoolSto, sizeof(l_medPoolSto), sizeof(l_medPoolSto[0]));
    QF_poolInit(l_lrgPoolSto, sizeof(l_lrgPoolSto), sizeof(l_lrgPoolSto[0]));
    QActive_psInit(l_subscrSto, Q_DIM(l_subscrSto));

    Bus_ctor();
    Controller_ctor();
    Sensor_ctor();
    Console_ctor();
    Hog_ctor();
    Display_ctor();

    QActive_setAttr(AO_Bus,        TASK_NAME_ATTR, "Bus");
    QActive_setAttr(AO_Controller, TASK_NAME_ATTR, "Ctrl");
    QActive_setAttr(AO_Sensor,     TASK_NAME_ATTR, "Sensor");
    QActive_setAttr(AO_Console,    TASK_NAME_ATTR, "Console");
    QActive_setAttr(AO_Hog,        TASK_NAME_ATTR, "Hog");
    QActive_setAttr(AO_Display,    TASK_NAME_ATTR, "Display");

    /* Порядок старту важливий: QActive_start() одразу виконує початковий перехід AO,
     * і події, які AO надсилає в ньому, мають потрапити в уже створену чергу отримувача.
     * Controller в entry стану disarmed надсилає OLED_SNAP до Display, тому Display
     * стартує раніше за Controller (інакше Q_onError qf_port/130 при старті). */
    QActive_start(AO_Bus,        AO_PRIO_BUS,        l_busQSto,  Q_DIM(l_busQSto),  l_busStk,  sizeof(l_busStk),  (void *)0);
    QActive_start(AO_Display,    AO_PRIO_DISPLAY,    l_dispQSto, Q_DIM(l_dispQSto), l_dispStk, sizeof(l_dispStk), (void *)0);
    QActive_start(AO_Console,    AO_PRIO_CONSOLE,    l_conQSto,  Q_DIM(l_conQSto),  l_conStk,  sizeof(l_conStk),  (void *)0);
    QActive_start(AO_Hog,        AO_PRIO_HOG,        l_hogQSto,  Q_DIM(l_hogQSto),  l_hogStk,  sizeof(l_hogStk),  (void *)0);
    QActive_start(AO_Sensor,     AO_PRIO_SENSOR,     l_sensQSto, Q_DIM(l_sensQSto), l_sensStk, sizeof(l_sensStk), (void *)0);
    QActive_start(AO_Controller, AO_PRIO_CONTROLLER, l_ctrlQSto, Q_DIM(l_ctrlQSto), l_ctrlStk, sizeof(l_ctrlStk), (void *)0);

    bsp_register_ao(AO_Bus,        (uint8_t)Q_DIM(l_busQSto));
    bsp_register_ao(AO_Controller, (uint8_t)Q_DIM(l_ctrlQSto));
    bsp_register_ao(AO_Sensor,     (uint8_t)Q_DIM(l_sensQSto));
    bsp_register_ao(AO_Console,    (uint8_t)Q_DIM(l_conQSto));
    bsp_register_ao(AO_Hog,        (uint8_t)Q_DIM(l_hogQSto));
    bsp_register_ao(AO_Display,    (uint8_t)Q_DIM(l_dispQSto));

    uwTickFreq = (HAL_TickFreqTypeDef)(1000U / configTICK_RATE_HZ);
    return QF_run();
}

void SystemClock_Config(void) {
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
    __HAL_FLASH_SET_LATENCY(FLASH_LATENCY_1);
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    RCC_OscInitStruct.HSIState = RCC_HSI_ON;
    RCC_OscInitStruct.HSIDiv = RCC_HSI_DIV1;
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) { Error_Handler(); }
    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
    RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV1;
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_1) != HAL_OK) { Error_Handler(); }
}

static void MX_ADC1_Init(void) {
    hadc1.Instance = ADC1;
    __HAL_RCC_ADC_CONFIG(RCC_ADCCLKSOURCE_SYSCLK);
    __HAL_RCC_ADC_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    /* PA0 analog (MODER bits 1:0 = 11) */
    GPIOA->MODER |= (3UL << (0U * 2U));
    GPIOA->PUPDR &= ~(3UL << (0U * 2U));
    /* ADC1 clock /2, 12-bit, single conv, CH0 */
    ADC1->CFGR2 = (1UL << ADC_CFGR2_CKMODE_Pos);
    ADC1->CHSELR = (1UL << 0U);
    ADC1->CR |= ADC_CR_ADVREGEN;
    for (volatile int i = 0; i < 400; i++) { __NOP(); }
    ADC1->CR |= ADC_CR_ADCAL;
    while ((ADC1->CR & ADC_CR_ADCAL) != 0U) {}
}

static void MX_I2C1_Init(void) {
    hi2c1.Instance = I2C1;
    __HAL_RCC_I2C1_CONFIG(RCC_I2C1CLKSOURCE_PCLK1);
    __HAL_RCC_GPIOB_CLK_ENABLE();
    /* PB8 (SCL), PB9 (SDA): AF6, Open-Drain, NoPull */
    for (uint32_t p = 8U; p <= 9U; p++) {
        GPIOB->MODER = (GPIOB->MODER & ~(3UL << (p * 2U))) | (2UL << (p * 2U));
        GPIOB->OTYPER |= (1UL << p);
        GPIOB->PUPDR &= ~(3UL << (p * 2U));
        uint32_t idx = (p - 8U) * 4U;
        GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFUL << idx)) | (6UL << idx);
    }
    __HAL_RCC_I2C1_CLK_ENABLE();
    I2C1->CR1 &= ~I2C_CR1_PE;
    I2C1->TIMINGR = 0x10805D88U;
    I2C1->CR1 |= I2C_CR1_PE;
}

static void MX_USART2_UART_Init(void) {
    huart2.Instance = USART2;
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    /* PA2 (TX), PA3 (RX): AF1, Push-Pull, NoPull */
    for (uint32_t p = 2U; p <= 3U; p++) {
        GPIOA->MODER = (GPIOA->MODER & ~(3UL << (p * 2U))) | (2UL << (p * 2U));
        GPIOA->OTYPER &= ~(1UL << p);
        GPIOA->PUPDR &= ~(3UL << (p * 2U));
        uint32_t idx = p * 4U;
        GPIOA->AFR[0] = (GPIOA->AFR[0] & ~(0xFUL << idx)) | (1UL << idx);
    }
    /* 48 MHz / 115200 = 416.67 -> BRR = 417, 8N1, TE | RE | UE */
    USART2->BRR = 417U;
    USART2->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;
}

static void MX_GPIO_Init(void) {
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    /* PA5, PA6 output push-pull low */
    GPIOA->BRR = (1UL << 5U) | (1UL << 6U);
    for (uint32_t p = 5U; p <= 6U; p++) {
        GPIOA->MODER = (GPIOA->MODER & ~(3UL << (p * 2U))) | (1UL << (p * 2U));
        GPIOA->OTYPER &= ~(1UL << p);
        GPIOA->PUPDR &= ~(3UL << (p * 2U));
    }
    /* PA7 input pull-up */
    GPIOA->MODER &= ~(3UL << (7U * 2U));
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3UL << (7U * 2U))) | (1UL << (7U * 2U));
}

void Error_Handler(void) {
    __disable_irq();
    while (1) {}
}