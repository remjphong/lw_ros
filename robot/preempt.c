#include "rtos.h"

#if defined(SCENARIO_preempt)
static _Alignas(8) uint32_t low_stack[256], high_stack[256];
static volatile uint32_t progress;
static volatile bool interrupted;

struct observation {
    uint32_t us;
    const char *event;
    int task;
    uint32_t value;
};
static struct observation observations[256];
static unsigned count, dropped;

void trace_event(uint32_t us, const char *event, int task, uint32_t value)
{
    uint32_t mask = port_lock();
    if (count < sizeof observations / sizeof observations[0])
        observations[count++] = (struct observation){us, event, task, value};
    else
        ++dropped;
    port_restore(mask);
}

static char *number(char *out, uint32_t value)
{
    char digits[10];
    unsigned n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n)
        *out++ = digits[--n];
    return out;
}

static void dump(void)
{
    uint32_t mask = port_lock();
    unsigned limit = count;
    unsigned overflow = dropped;
    port_restore(mask);
    port_line("us,event,task,value");
    for (unsigned i = 0; i < limit; ++i) {
        const struct observation *r = &observations[i];
        char line[96], *p = number(line, r->us);
        *p++ = ',';
        const char *s = r->event;
        while (*s && p < line + 60)
            *p++ = *s++;
        *p++ = ',';
        if (r->task < 0)
            *p++ = '-';
        p = number(p, r->task < 0 ? 0u - (unsigned)r->task : (unsigned)r->task);
        *p++ = ',';
        *number(p, r->value) = 0;
        port_line(line);
    }
    port_line(overflow ? "RESULT FAIL trace overflow" : "RESULT PASS preempt");
}

static void park(void)
{
    for (;;)
        os_sleep_until(os_ticks() + 1000u);
}

static void high(void *arg)
{
    (void)arg;
    uint32_t wake = os_ticks() + 8u;
    port_line("HIGH sleep");
    os_sleep_until(wake);
    if ((int32_t)(os_ticks() - wake) < 0 || progress == 0) {
        port_line("RESULT FAIL high woke early or low never ran");
        park();
    }
    port_line("HIGH woke during low");
    interrupted = true;
    park();
}

static void low(void *arg)
{
    (void)arg;
    port_line("LOW busy");
    while (!interrupted)
        ++progress;
    port_line("LOW resumed");
    dump();
    park();
}

void robot_main(void)
{
    port_line("BOOT preempt");
    os_init();
    if (os_create(low, NULL, 1, low_stack, 256) < 0 ||
        os_create(high, NULL, 3, high_stack, 256) < 0) {
        port_line("RESULT FAIL create");
        for (;;) {}
    }
    os_start();
    port_line("RESULT FAIL os_start returned");
    for (;;) {}
}
#endif
