# Cortex-M3 port

Build requirements are ARM bare-metal GCC and binutils, GNU Make, Python 3 and
QEMU system ARM. Run from the repository root.

```sh
make -C platform fixture-boot
make -C platform fixture-preempt
make -C platform SCENARIO=preempt run
make -C platform SCENARIO=preempt size
```

`make -C platform smoke` runs both isolated fixtures on `lm3s6965evb` with
`-icount shift=4,sleep=off`. The firmware build links the kernel and robot sources
and accepts `demo`, `preempt`, `ipc`, `load` and `stress`. It rebuilds for the
selected scenario and writes the ELF and linker map to
`platform/build/<scenario>/`. The runner requires a complete UART line beginning
with `RESULT PASS` and a clean QEMU exit. It stops QEMU after the terminal marker
and returns a failure for `RESULT FAIL`, an absent marker or a QEMU error.
`QEMU_TIMEOUT` is the timeout in seconds (default 60).

The linker maps the vector table at flash address `0x00000000` (256 KiB flash)
and static data at SRAM address `0x20000000` (64 KiB SRAM). The top 2 KiB of SRAM
are reserved for MSP. Each task receives a separate 8-byte-aligned PSP with a
basic Cortex-M3 hardware frame and eight software-saved registers.

The QEMU machine uses a 12.5 MHz guest clock with the reset clock divider.
SysTick runs every 1 ms. It establishes the guest clock before `robot_main`.
SVC dispatches the first task and enables scheduler tick delivery on subsequent
SysTick interrupts, keeping the existing timebase phase. `port_us()` combines the
SysTick interrupt count and the counter phase. It returns a 32-bit timestamp in
microseconds, modulo 2³², and accounts for one pending tick. Interrupt masking
must be brief enough to service SysTick before a second expiry coalesces into
the pending bit. The UART is configured for 115200 baud, 8N1 on the QEMU model.

For each PendSV pair, `SWITCH_BEGIN` samples before reading PSP and saving
`r4–r11`. `SWITCH_END` samples after `os_switch(saved_sp)`, just before the
restore path. The interval includes the save, scheduler work, and the begin
trace insertion. It excludes hardware exception entry and stacking, PendSV
entry through the begin sample, the end insertion, the software restore and
exception return. First dispatch via SVC has no PendSV pair. The fixture checks
sub-tick resolution and reports adjacent `port_us()` deltas to show the effect
of 1 µs quantization. Treat all timings as QEMU guest measurements.
