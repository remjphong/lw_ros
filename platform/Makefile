SCENARIO ?= demo
CROSS ?= arm-none-eabi-
BUILD ?= /tmp/robotos-$(shell id -u)-$(notdir $(CURDIR))-$(SCENARIO)
CFLAGS := -mcpu=cortex-m3 -mthumb -O2 -g -std=c11 -ffreestanding -ffunction-sections -fdata-sections -Wall -Wextra
SOURCES := port.c port.S $(wildcard ../kernel/*.c ../robot/*.c)
ELF := $(BUILD)/robot.elf
.PHONY: all clean run
all:
	mkdir -p $(BUILD)
	$(CROSS)gcc $(CFLAGS) -DSCENARIO_$(SCENARIO)=1 $(INCLUDES) -I../kernel/include $(SOURCES) -nostartfiles --specs=nosys.specs -Wl,--gc-sections,-Map,$(BUILD)/robot.map -Tlm3s.ld -o $(ELF)
	$(CROSS)size -A $(ELF)
run: all
	python3 run.py $(ELF)
clean:
	rm -f $(ELF) $(BUILD)/robot.map
.PHONY: smoke
smoke:
	$(MAKE) SCENARIO=smoke INCLUDES=-Ifixture SOURCES="port.c port.S fixture/smoke.c fixture/probe.S" run
