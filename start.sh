#!/bin/bash
set -eu
cd "$(dirname "$0")"
for cmd in arm-none-eabi-gcc qemu-system-arm python3; do
 command -v "$cmd" >/dev/null || { echo "Thiếu $cmd. Chạy sudo apt install gcc-arm-none-eabi qemu-system-arm python3"; exit 1; }
done
(cd platform
 for mode in 0 1; do
 arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -std=c11 -Os -ffreestanding -I../kernel/include -DLOAD=$mode startup.S port.S port.c memory.c ../kernel/rtos.c ../robot/trace.c ../wave/firmware.c -nostdlib -T lm3s.ld -o ../wave/mode$mode.elf -lgcc
 done)
exec python3 wave/server.py
