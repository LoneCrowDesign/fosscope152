TARGET  := fosscope
BUILD   := build
SRCS    := $(wildcard src/*.c)
OBJS    := $(SRCS:src/%.c=$(BUILD)/%.o)

CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size

CFLAGS  := -mcpu=cortex-m3 -mthumb -Os -g3 -std=c11 -Wall -Wextra -Werror \
           -ffreestanding -ffunction-sections -fdata-sections -fno-common -MMD -MP
LDFLAGS := -mcpu=cortex-m3 -mthumb -nostdlib -nostartfiles -T ld/app.ld \
           -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map -Wl,--print-memory-usage

all: $(BUILD)/$(TARGET).bin check

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS) ld/app.ld
	$(CC) $(LDFLAGS) $(OBJS) -lgcc -o $@
	$(SIZE) $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

check: $(BUILD)/$(TARGET).bin
	python3 -I tools/check_image.py $<

$(BUILD):
	mkdir -p $@

flash: $(BUILD)/$(TARGET).bin check
	python3 -I tools/flash.py $<

clean:
	rm -rf $(BUILD)

.PHONY: all check flash clean
-include $(OBJS:.o=.d)
