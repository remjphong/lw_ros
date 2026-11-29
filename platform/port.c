#include <stdint.h>
#include "rtos.h"
#define REG(a) (*(volatile uint32_t *)(a))
#define UART 0x4000c000u
static volatile uint32_t tick_us;
extern uint32_t _sdata, _edata, _ldata, _sbss, _ebss;
extern void trace_event(uint32_t, const char *, int, uint32_t);

static void uart_char(char c) {
    while (REG(UART + 0x18) & (1u << 5)) {}
    REG(UART) = (uint32_t)c;
}
void port_line(const char *line) {
    while (*line) uart_char(*line++);
    uart_char('\n');
}
void fault_handler(void) {
    port_line("RESULT FAIL CPU fault");
    for (;;) {}
}
void reset_handler(void) {
    uint32_t *src = &_ldata;
    for (uint32_t *p = &_sdata; p < &_edata; ++p) *p = *src++;
    for (uint32_t *p = &_sbss; p < &_ebss; ++p) *p = 0;
    /* LM3S6965 PLL / 4. QEMU Stellaris derives SYSCLK from SYSDIV. */
    REG(0x400fe060u) = (REG(0x400fe060u) & ~0x07c02800u) | 0x01c00000u;
    REG(0x400fe104u) |= 1u;
    (void)REG(0x400fe104u);
    REG(UART + 0x30) = 0;
    REG(UART + 0x24) = 27;
    REG(UART + 0x28) = 8;
    REG(UART + 0x2c) = 0x60;
    REG(UART + 0x30) = 0x301;
    REG(0xe000ed20u) = 0x80ff0000u;
    REG(0xe000e014u) = 49999;
    REG(0xe000e018u) = 0;
    port_line("BOOT RobotOS Cortex-M3");
    robot_main();
    fault_handler();
}
void systick_handler(void) {
    tick_us += 1000;
    os_tick_isr();
}
uint32_t port_us(void) {
    uint32_t prior = port_lock();
    uint32_t base = tick_us;
    uint32_t remaining = REG(0xe000e018u);
    if (REG(0xe000ed04u) & (1u << 26)) {
        base += 1000;
        remaining = REG(0xe000e018u);
    }
    port_restore(prior);
    return remaining ? base + (49999u - remaining) / 50u : base;
}
void switch_begin(void) { trace_event(port_us(), "SWITCH_BEGIN", -1, 0); }
void switch_end(void) { trace_event(port_us(), "SWITCH_END", -1, 0); }
uint32_t port_lock(void) {
    uint32_t prior;
    __asm volatile("mrs %0, primask\n cpsid i" : "=r"(prior) :: "memory");
    return prior;
}
void port_restore(uint32_t prior) {
    __asm volatile("msr primask, %0" :: "r"(prior) : "memory");
}
void port_pend(void) {
    REG(0xe000ed04u) = 1u << 28;
    __asm volatile("dsb\n isb" ::: "memory");
}
uint32_t *port_stack(uint32_t *end, void (*entry)(void *), void *arg) {
    uint32_t *sp = (uint32_t *)((uintptr_t)end & ~(uintptr_t)7);
    *--sp = 1u << 24;
    *--sp = (uintptr_t)entry & ~1u;
    *--sp = (uintptr_t)fault_handler;
    for (int i = 0; i < 4; ++i) *--sp = 0;
    *--sp = (uintptr_t)arg;
    for (int i = 0; i < 8; ++i) *--sp = 0;
    return sp;
}
