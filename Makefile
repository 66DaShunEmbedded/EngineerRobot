# GNU Make build for the STM32F103CB target.

PROJECT := RM2027-Template-F103
BUILD ?= Debug

ifeq ($(filter $(BUILD),Debug Release),)
$(error BUILD must be Debug or Release)
endif

TOOLCHAIN_PREFIX ?= arm-none-eabi-
CC      := $(TOOLCHAIN_PREFIX)gcc
CXX     := $(TOOLCHAIN_PREFIX)g++
OBJCOPY := $(TOOLCHAIN_PREFIX)objcopy
SIZE    := $(TOOLCHAIN_PREFIX)size

BUILD_DIR := build/make/$(BUILD)
TARGET    := $(BUILD_DIR)/$(PROJECT)

override SYSTEMVIEW_ENABLED := $(shell awk '/^[[:space:]]*\#define[[:space:]]+RM_ENABLE_SYSTEMVIEW[[:space:]]+[01][[:space:]]*$$/ { print $$3 }' os/diagnostic_config.h)
ifeq ($(filter $(SYSTEMVIEW_ENABLED),0 1),)
$(error os/diagnostic_config.h must define RM_ENABLE_SYSTEMVIEW as 0 or 1)
endif

C_SOURCES := \
	Core/Src/main.c \
	Core/Src/gpio.c \
	Core/Src/can.c \
	Core/Src/dma.c \
	Core/Src/spi.c \
	Core/Src/tim.c \
	Core/Src/usart.c \
	Core/Src/stm32f1xx_it.c \
	Core/Src/stm32f1xx_hal_msp.c \
	Core/Src/sysmem.c \
	Core/Src/syscalls.c \
	Core/Src/system_stm32f1xx.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_gpio_ex.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_can.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_rcc.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_rcc_ex.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_gpio.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_dma.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_cortex.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_pwr.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_flash.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_flash_ex.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_exti.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_spi.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_tim.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_tim_ex.c \
	Drivers/STM32F1xx_HAL_Driver/Src/stm32f1xx_hal_uart.c \
	os/FreeRTOS-Kernel/croutine.c \
	os/FreeRTOS-Kernel/event_groups.c \
	os/FreeRTOS-Kernel/list.c \
	os/FreeRTOS-Kernel/queue.c \
	os/FreeRTOS-Kernel/stream_buffer.c \
	os/FreeRTOS-Kernel/tasks.c \
	os/FreeRTOS-Kernel/timers.c \
	os/FreeRTOS-Kernel/portable/GCC/ARM_CM3/port.c \
	os/diagnostic_hook.c

CXX_SOURCES := \
	application/app_entry.cpp \
	os/os_entry.cpp

ASM_SOURCES := startup_stm32f103xb.s

ifeq ($(SYSTEMVIEW_ENABLED),1)
C_SOURCES += \
	os/SystemView/FreeRTOS/Config/Cortex-M/SEGGER_SYSVIEW_Config_FreeRTOS.c \
	os/SystemView/FreeRTOS/SEGGER_SYSVIEW_FreeRTOS.c \
	os/SystemView/SEGGER/Syscalls/SEGGER_RTT_Syscalls_GCC.c \
	os/SystemView/SEGGER/SEGGER_RTT_printf.c \
	os/SystemView/SEGGER/SEGGER_RTT.c \
	os/SystemView/SEGGER/SEGGER_SYSVIEW.c
ASM_SOURCES += os/SystemView/SEGGER/SEGGER_RTT_ASM_ARMv7M.s
endif

INCLUDES := \
	Core/Inc \
	Drivers/STM32F1xx_HAL_Driver/Inc \
	Drivers/STM32F1xx_HAL_Driver/Inc/Legacy \
	Drivers/CMSIS/Device/ST/STM32F1xx/Include \
	Drivers/CMSIS/Include \
	os \
	os/FreeRTOS-Kernel/include \
	os/FreeRTOS-Kernel/portable/GCC/ARM_CM3 \
	os/SystemView/Config \
	os/SystemView/FreeRTOS \
	os/SystemView/SEGGER

DEFINES := \
	USE_HAL_DRIVER \
	STM32F103xB \
	TRUE=1 \
	FALSE=0 \
	APP_NAME=$(PROJECT)

ifeq ($(BUILD),Debug)
DEFINES += DEBUG
OPT_FLAGS := -Og
else
OPT_FLAGS := -O3
endif

CPU_FLAGS := -mcpu=cortex-m3 -mthumb
DEBUG_FLAGS := -g3 -gdwarf-4
SECTION_FLAGS := -fdata-sections -ffunction-sections -fstack-usage
DEPEND_FLAGS := -MMD -MP
WARNING_FLAGS := \
	-Wfatal-errors \
	-Wall \
	-Wextra \
	-Wpedantic \
	-Wshadow \
	-Wdouble-promotion \
	-Wlogical-op \
	-Wpointer-arith \
	-Wmissing-field-initializers \
	-Wno-unused-parameter \
	-Wno-unused-const-variable \
	-Wno-packed-bitfield-compat

CPPFLAGS := $(addprefix -D,$(DEFINES)) $(addprefix -I,$(INCLUDES))
COMMON_FLAGS := $(CPU_FLAGS) $(OPT_FLAGS) $(DEBUG_FLAGS) $(SECTION_FLAGS) $(DEPEND_FLAGS) -pipe $(WARNING_FLAGS)
CFLAGS := $(COMMON_FLAGS) -std=gnu11
CXXFLAGS := $(COMMON_FLAGS) -std=gnu++14 -fno-rtti -fno-exceptions -fno-threadsafe-statics
ASFLAGS := $(CPU_FLAGS) $(OPT_FLAGS) $(DEBUG_FLAGS) $(DEPEND_FLAGS) -x assembler-with-cpp
LDFLAGS := $(CPU_FLAGS) -TSTM32F103xx_FLASH.ld --specs=nano.specs \
	-Wl,-Map=$(TARGET).map,--gc-sections,--print-memory-usage
LDLIBS := -lm

C_OBJECTS   := $(addprefix $(BUILD_DIR)/,$(C_SOURCES:.c=.o))
CXX_OBJECTS := $(addprefix $(BUILD_DIR)/,$(CXX_SOURCES:.cpp=.o))
ASM_OBJECTS := $(addprefix $(BUILD_DIR)/,$(ASM_SOURCES:.s=.o))
OBJECTS     := $(C_OBJECTS) $(CXX_OBJECTS) $(ASM_OBJECTS)
DEPS        := $(OBJECTS:.o=.d)

.PHONY: all clean size

all: $(TARGET).elf $(TARGET).bin $(TARGET).hex

$(TARGET).elf: $(OBJECTS) STM32F103xx_FLASH.ld
	@mkdir -p $(@D)
	$(CXX) $(OBJECTS) $(LDFLAGS) $(LDLIBS) -o $@
	$(SIZE) $@

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.s
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(ASFLAGS) -c $< -o $@

$(BUILD_DIR)/os/diagnostic_hook.o: CFLAGS += -Werror=return-type
$(BUILD_DIR)/os/os_entry.o: CXXFLAGS += -Werror=return-type

size: $(TARGET).elf
	$(SIZE) $<

clean:
	rm -rf build/make

-include $(DEPS)
