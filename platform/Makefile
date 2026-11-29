.DEFAULT_GOAL := all

CROSS ?= arm-none-eabi-
CROSS_COMPILE ?= $(CROSS)
CC := $(CROSS_COMPILE)gcc
SIZE := $(CROSS_COMPILE)size
QEMU ?= qemu-system-arm
PYTHON ?= python3
SCENARIO ?= demo
QEMU_TIMEOUT ?= 60
TIMEOUT ?= $(QEMU_TIMEOUT)

SCENARIOS := demo preempt ipc load stress
ifneq ($(words $(SCENARIO)),1)
$(error Choose one SCENARIO from $(SCENARIOS))
endif
ifeq ($(filter $(SCENARIOS),$(SCENARIO)),)
$(error Unknown SCENARIO '$(SCENARIO)'. Choose from $(SCENARIOS))
endif

ARCH_FLAGS := -mcpu=cortex-m3 -mthumb
CFLAGS := $(ARCH_FLAGS) -std=c11 -Os -g -ffreestanding \
          -ffunction-sections -fdata-sections -Wall -Wextra
LDFLAGS := -nostdlib -T lm3s.ld -Wl,--gc-sections
PORT_SOURCES := startup.S port.S port.c memory.c
KERNEL_SOURCES := $(wildcard ../kernel/*.c)
ROBOT_SOURCES := $(wildcard ../robot/*.c)
ELF := build/$(SCENARIO)/robotos.elf
QEMU_ARGS := -machine lm3s6965evb -display none -monitor none -serial stdio

.PHONY: all run size check-inputs fixture-boot fixture-preempt smoke clean
all: check-inputs
	mkdir -p $(dir $(ELF))
	$(CC) $(CPPFLAGS) -I../kernel/include -DSCENARIO_$(SCENARIO)=1 $(CFLAGS) \
	    $(PORT_SOURCES) $(KERNEL_SOURCES) $(ROBOT_SOURCES) \
	    $(LDFLAGS) -Wl,-Map,$(ELF:.elf=.map) -o $(ELF) -lgcc

check-inputs:
	@test -f ../kernel/include/rtos.h && test -n "$(KERNEL_SOURCES)" && test -n "$(ROBOT_SOURCES)" || \
	    { echo 'Integrated build requires kernel/include/rtos.h, kernel/*.c and robot/*.c.' >&2; exit 1; }

run: all
	$(PYTHON) run.py $(TIMEOUT) $(QEMU) $(QEMU_ARGS) -kernel $(ELF)

size: all
	$(SIZE) -A $(ELF)

smoke: fixture-boot fixture-preempt

fixture-boot fixture-preempt: fixture-%:
	mkdir -p build/fixture-$*
	$(CC) $(CPPFLAGS) -Ifixture -DFIXTURE_$*=1 $(CFLAGS) \
	    $(PORT_SOURCES) fixture/smoke.c fixture/probe.S \
	    $(LDFLAGS) -Wl,-Map,build/fixture-$*/port.map -o build/fixture-$*/port.elf -lgcc
	$(SIZE) -A build/fixture-$*/port.elf
	$(PYTHON) run.py $(TIMEOUT) $(QEMU) $(QEMU_ARGS) \
	    -icount shift=4,sleep=off -kernel build/fixture-$*/port.elf

clean:
	rm -rf build
