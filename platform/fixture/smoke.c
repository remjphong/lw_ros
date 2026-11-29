#include "rtos.h"
#include "../port_hw.h"

#define TASKS 2u
#define WORDS 128u
#define GUARD 0x174b93cau

static volatile uint32_t data_probe = 0x12345678u;
static volatile uint32_t bss_probe;
static volatile uint32_t ticks;
static _Alignas(8) uint32_t stacks[TASKS][WORDS];
static uint32_t *saved[TASKS];
static unsigned current;

volatile uint32_t fixture_selects[TASKS];
volatile uint32_t fixture_checks[TASKS];

static uint32_t begins, ends, begin_us, min_switch = UINT32_MAX, max_switch;
static volatile uint32_t min_tick = UINT32_MAX, max_tick;
static uint32_t prev_tick;

extern void fixture_task(void *arg);
extern void fixture_spin(uint32_t iterations);

static __attribute__((noreturn)) void halt(const char *result)
{
    port_line(result);
    for (;;) {
        __asm volatile ("wfi");
    }
}

static void number(const char *name, uint32_t value)
{
    char line[48];
    char digits[10];
    unsigned used = 0, pos = 0;
    while (*name) {
        line[pos++] = *name++;
    }
    do {
        digits[used++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    while (used) {
        line[pos++] = digits[--used];
    }
    line[pos] = '\0';
    port_line(line);
}

static void check_clock(void)
{
    uint32_t before = port_us();
    /* Two instructions per iteration, 16 virtual ns per instruction.
       This expects ~8 ms plus handler and call overhead. */
    fixture_spin(250000);
    uint32_t after = port_us();
    uint32_t elapsed = after - before;
    if (elapsed < 8000 || elapsed > 8300) {
        number("clock span us=", elapsed);
        halt("RESULT FAIL SysTick clock calibration");
    }
    number("clock span us=", elapsed);

    uint32_t min_step = UINT32_MAX;
    uint32_t min_overhead = UINT32_MAX, max_overhead = 0;
    before = port_us();
    for (unsigned i = 0; i < 2000; ++i) {
        uint32_t next = port_us();
        elapsed = next - before;
        if (elapsed > 20) {
            halt("RESULT FAIL guest clock moved backwards or skipped");
        }
        if (elapsed && elapsed < min_step) {
            min_step = elapsed;
        }
        before = next;
        uint32_t start = port_us();
        uint32_t stop = port_us();
        uint32_t cost = stop - start;
        if (cost < min_overhead) {
            min_overhead = cost;
        }
        if (cost > max_overhead) {
            max_overhead = cost;
        }
    }
    number("observed positive clock step us=", min_step);
    number("adjacent port_us min us=", min_overhead);
    number("adjacent port_us max us=", max_overhead);
    if (min_step != 1) {
        halt("RESULT FAIL microsecond resolution");
    }
}

static void check_pending_tick(void)
{
    /* Wait until late in a period, then force a read across one masked wrap. */
    while (port_us() % 1000u < 920u) {
    }
    uint32_t prior = port_lock();
    uint32_t before = port_us();
    fixture_spin(4000);
    uint32_t pending = SCB_ICSR & ICSR_PENDSTSET;
    uint32_t masked = port_us();
    port_restore(prior);
    uint32_t after = port_us();
    if (!pending || masked - before < 128 || masked - before > 140 ||
        after - masked > 20) {
        halt("RESULT FAIL timebase across pending SysTick");
    }
    number("masked wrap span us=", masked - before);
}

#ifdef FIXTURE_boot
static void boot_task(void *arg)
{
    if (arg != &stacks[0][0]) {
        halt("RESULT FAIL initial r0");
    }
    while (ticks < 8) {
        __asm volatile ("wfi");
    }
    number("kernel ticks=", ticks);
    number("tick interval min us=", min_tick);
    number("tick interval max us=", max_tick);
    if (min_tick < 990 || max_tick > 1010) {
        halt("RESULT FAIL tick interval");
    }
    halt("RESULT PASS boot and tick");
}
#endif

void robot_main(void)
{
    if (data_probe != 0x12345678u || bss_probe != 0u) {
        halt("RESULT FAIL data/bss");
    }
    port_line("BOOT data/bss and UART OK");
    check_clock();
    check_pending_tick();

    uint32_t outer = port_lock();
    uint32_t inner = port_lock();
    port_restore(inner);
    uint32_t locked = port_lock();
    port_restore(outer);
    uint32_t unlocked = port_lock();
    port_restore(unlocked);
    if (outer || inner != 1 || locked != 1 || unlocked) {
        halt("RESULT FAIL nested PRIMASK");
    }
    port_line("PRIMASK nesting OK");

    for (unsigned i = 0; i < TASKS; ++i) {
        stacks[i][0] = GUARD;
#ifdef FIXTURE_boot
        saved[i] = port_stack(stacks[i] + WORDS, boot_task, &stacks[i][0]);
#else
        saved[i] = port_stack(stacks[i] + WORDS - i, fixture_task,
                              (void *)(uintptr_t)i);
#endif
    }
    port_start();
}

void os_tick_isr(void)
{
    uint32_t now = port_us();
    if (ticks) {
        uint32_t interval = now - prev_tick;
        if (interval < min_tick) {
            min_tick = interval;
        }
        if (interval > max_tick) {
            max_tick = interval;
        }
    }
    prev_tick = now;
    ++ticks;
#ifdef FIXTURE_preempt
    port_pend();
#endif
}

uint32_t *os_switch(uint32_t *saved_sp)
{
    uint32_t msp, ipsr;
    __asm volatile ("mrs %0, msp\n mrs %1, ipsr" : "=r"(msp), "=r"(ipsr));
    if ((msp & 7u) || (ipsr != (saved_sp ? 14u : 11u))) {
        halt("RESULT FAIL handler stack or exception");
    }
    if (saved_sp) {
        uintptr_t sp = (uintptr_t)saved_sp;
        if ((sp & 7u) || sp < (uintptr_t)&stacks[current][1] ||
            sp > (uintptr_t)(stacks[current] + WORDS - 16) ||
            stacks[current][0] != GUARD) {
            halt("RESULT FAIL saved PSP outside task stack");
        }
        saved[current] = saved_sp;
        current ^= 1;
    }
    ++fixture_selects[current];
    return saved[current];
}

void trace_event(uint32_t us, const char *event, int task, uint32_t value)
{
    if (task != -1 || value != 0) {
        halt("RESULT FAIL invalid switch trace metadata");
    }
    if (event[7] == 'B' && begins == ends) {
        ++begins;
        begin_us = us;
    } else if (event[7] == 'E' && begins == ends + 1) {
        ++ends;
        uint32_t delta = us - begin_us;
        if (delta < min_switch) {
            min_switch = delta;
        }
        if (delta > max_switch) {
            max_switch = delta;
        }
    } else {
        halt("RESULT FAIL unpaired switch trace");
    }
}

void fixture_preempt_pass(void)
{
    port_lock();
    if (begins != ends || ends < 32 || min_switch > max_switch ||
        stacks[0][0] != GUARD || stacks[1][0] != GUARD) {
        halt("RESULT FAIL incomplete switch evidence");
    }
    number("task A verified dispatch=", fixture_checks[0]);
    number("task B verified dispatch=", fixture_checks[1]);
    number("paired PendSV intervals=", ends);
    number("fixture switch min us=", min_switch);
    number("fixture switch max us=", max_switch);
    halt("RESULT PASS two PSP stacks and r4-r11 survived SysTick preemption");
}

void fixture_corrupt(void)
{
    halt("RESULT FAIL corrupted register or local stack value");
}
