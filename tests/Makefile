CC := gcc
BUILD_DIR := build
TARGET := $(BUILD_DIR)/unit_tests

CFLAGS_COMMON := -std=c11 -O0 -g -Wall -Wextra \
	-Iunity -Ifakes \
	-I../firmware/Devices/Inc \
	-I../firmware/App/Inc

COV_FLAGS := --coverage

PROD_SRCS := \
	../firmware/Devices/Src/mpu6050.c \
	../firmware/Devices/Src/ssd1306.c \
	../firmware/Devices/Src/ldr.c \
	../firmware/App/Src/recorder.c \
	../firmware/App/Src/cli.c \
	../firmware/App/Src/selftest.c \
	../firmware/App/Src/perf_stats.c \
	../firmware/App/Src/evt_log.c

TEST_SRCS := \
	unity/unity.c \
	fakes/fake_bus.c \
	test_devices.c \
	test_app.c \
	test_perf.c \
	test_evt.c \
	test_main.c

PROD_OBJS := $(addprefix $(BUILD_DIR)/,$(notdir $(PROD_SRCS:.c=.o)))
TEST_OBJS := $(addprefix $(BUILD_DIR)/,$(notdir $(TEST_SRCS:.c=.o)))

vpath %.c ../firmware/Devices/Src ../firmware/App/Src unity fakes .

.PHONY: all test coverage clean

all: test

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(PROD_OBJS): $(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS_COMMON) $(COV_FLAGS) -c $< -o $@

$(TEST_OBJS): $(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS_COMMON) -c $< -o $@

$(TARGET): $(PROD_OBJS) $(TEST_OBJS)
	$(CC) $(COV_FLAGS) $(PROD_OBJS) $(TEST_OBJS) -o $@

test: clean $(TARGET)
	./$(TARGET)
	@echo "=== Line Coverage (gcov: Devices + App) ==="
	@gcov -n $(BUILD_DIR)/*.gcno | grep -E "File '\.\./firmware/|Lines executed:"

clean:
	rm -rf $(BUILD_DIR) *.gcov