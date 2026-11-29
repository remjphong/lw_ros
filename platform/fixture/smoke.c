#include <stdint.h>
#include "rtos.h"
static _Alignas(8) uint32_t stacks[2][128];
static uint32_t *saved[2];
static unsigned active;
volatile unsigned ran[2];
static volatile unsigned ticks;
extern void probe(void *);
void trace_event(uint32_t us, const char *event, int task, uint32_t value) {
    (void)us; (void)event; (void)task; (void)value;
}
void os_tick_isr(void) {
    ++ticks;
    if (ticks == 12) {
        port_line(ran[0] && ran[1] ? "RESULT PASS boot tick two tasks" : "RESULT FAIL missing task");
    }
    port_pend();
}
uint32_t *os_switch(uint32_t *sp) {
    if (sp) {
        saved[active] = sp;
        active ^= 1;
    }
    return saved[active];
}
void robot_main(void) {
    for (unsigned i = 0; i < 2; ++i)
        saved[i] = port_stack(stacks[i]+128, probe, (void *)(uintptr_t)i);
    port_start();
}
