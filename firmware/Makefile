TARGET = firmware
DEBUG = 1
OPT = -Os -flto -ffat-lto-objects
BUILD_DIR = build

USER_SOURCES = \
Platform/Src/platform_i2c.c \
Platform/Src/platform_io.c \
Platform/Src/platform_perf.c \
Platform/Src/platform_mem.c \
Devices/Src/mpu6050.c \
Devices/Src/ssd1306.c \
Devices/Src/ldr.c \
App/Src/recorder.c \
App/Src/perf_stats.c \
App/Src/evt_log.c \
App/Src/ao_bus.c \
App/Src/ao_sensor.c \
App/Src/ao_controller.c \
App/Src/ao_console.c \
App/Src/ao_display.c \
App/Src/ao_hog.c

RTOS_SOURCES = \
Middlewares/FreeRTOS/tasks.c \
Middlewares/FreeRTOS/queue.c \
Middlewares/FreeRTOS/list.c \
Middlewares/FreeRTOS/portable/GCC/ARM_CM0/port.c \
Middlewares/FreeRTOS/portable/GCC/ARM_CM0/portasm.c

QPC = Middlewares/qpc
QPC_SOURCES = \
$(QPC)/src/qf/qep_hsm.c \
$(QPC)/src/qf/qf_act.c \
$(QPC)/src/qf/qf_defer.c \
$(QPC)/src/qf/qf_dyn.c \
$(QPC)/src/qf/qf_mem.c \
$(QPC)/src/qf/qf_ps.c \
$(QPC)/src/qf/qf_qact.c \
$(QPC)/src/qf/qf_qeq.c \
$(QPC)/src/qf/qf_time.c \
$(QPC)/ports/freertos/qf_port.c

C_SOURCES = \
Core/Src/main.c \
Core/Src/bsp.c \
$(USER_SOURCES) \
$(RTOS_SOURCES) \
$(QPC_SOURCES) \
Core/Src/stm32c0xx_it.c \
Core/Src/stm32c0xx_hal_msp.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_cortex.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_rcc.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_rcc_ex.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_flash.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_flash_ex.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_gpio.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_dma.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_dma_ex.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_pwr.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_pwr_ex.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_exti.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_uart.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_uart_ex.c \
Core/Src/system_stm32c0xx.c \
Core/Src/sysmem.c \
Core/Src/syscalls.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_adc.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_adc_ex.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_i2c.c \
Drivers/STM32C0xx_HAL_Driver/Src/stm32c0xx_hal_i2c_ex.c

ASM_SOURCES = startup_stm32c031xx.s
PREFIX = arm-none-eabi-
CC = $(PREFIX)gcc
AS = $(PREFIX)gcc -x assembler-with-cpp
CP = $(PREFIX)objcopy
SZ = $(PREFIX)size
HEX = $(CP) -O ihex
BIN = $(CP) -O binary -S

CPU = -mcpu=cortex-m0plus
MCU = $(CPU) -mthumb

C_DEFS = -DUSE_HAL_DRIVER -DSTM32C031xx
FW_GIT_HASH := $(shell git -c safe.directory='*' rev-parse --short HEAD 2>/dev/null || echo unknown)
FW_GIT_DIRTY := $(shell git -c safe.directory='*' -c core.autocrlf=true diff --quiet HEAD -- . 2>/dev/null || echo -dirty)
C_DEFS += -DFW_GIT_HASH=\"$(FW_GIT_HASH)$(FW_GIT_DIRTY)\"
FW_DEFS ?=
C_DEFS += $(FW_DEFS)

C_INCLUDES = \
-ICore/Inc \
-IPlatform/Inc \
-IDevices/Inc \
-IApp/Inc \
-IMiddlewares/FreeRTOS/include \
-IMiddlewares/FreeRTOS/portable/GCC/ARM_CM0 \
-I$(QPC)/include \
-I$(QPC)/ports/freertos \
-IDrivers/STM32C0xx_HAL_Driver/Inc \
-IDrivers/STM32C0xx_HAL_Driver/Inc/Legacy \
-IDrivers/CMSIS/Device/ST/STM32C0xx/Include \
-IDrivers/CMSIS/Include

ASFLAGS = $(MCU) $(OPT) -Wall -fdata-sections -ffunction-sections
CFLAGS += $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -Wall -fdata-sections -ffunction-sections -fstack-usage
ifeq ($(DEBUG), 1)
CFLAGS += -g -gdwarf-2
endif
CFLAGS += -MMD -MP -MF"$(@:%.o=%.d)"

LDSCRIPT = STM32C031xx_FLASH.ld
LIBS = $(OPT) -ffunction-sections -fdata-sections -Wl,-u,_sbrk -lc -lm -lnosys
LDFLAGS = $(MCU) -specs=nano.specs -T$(LDSCRIPT) $(LIBS) -Wl,-Map=$(BUILD_DIR)/$(TARGET).map,--cref -Wl,--gc-sections -Wl,--print-memory-usage

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

OBJECTS = $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
USER_OBJECTS = $(addprefix $(BUILD_DIR)/,$(notdir $(USER_SOURCES:.c=.o)))
$(USER_OBJECTS): CFLAGS += -Wall -Wextra -Wstack-usage=512
$(BUILD_DIR)/port.o: CFLAGS += -DSysTick_Handler=xPortSysTickHandler
vpath %.c $(sort $(dir $(C_SOURCES)))
OBJECTS += $(addprefix $(BUILD_DIR)/,$(notdir $(ASM_SOURCES:.s=.o)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

$(BUILD_DIR)/%.o: %.c Makefile | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o: %.s Makefile | $(BUILD_DIR)
	$(AS) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) Makefile
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

$(BUILD_DIR)/%.hex: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(HEX) $< $@

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(BIN) $< $@

$(BUILD_DIR):
	mkdir $@

clean:
	-rm -fR $(BUILD_DIR)

-include $(wildcard $(BUILD_DIR)/*.d)
