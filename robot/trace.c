#include "rtos.h"
#include "trace.h"

/* Event names have static storage in all callers. */
typedef struct {
    uint32_t us;
    const char *name;
    int task;
    uint32_t value;
} record_t;

enum { CAPACITY = 1536, CALIBRATION_CALLS = 64 };
static record_t ring[CAPACITY];
static uint32_t next, count, lost;
static bool frozen;
static uint32_t observed_step, overhead_total;

void trace_event(uint32_t us, const char *event, int task, uint32_t value)
{
    uint32_t prior = port_lock();
    if (!frozen) {
        ring[next] = (record_t){us, event, task, value};
        next = (next + 1) % CAPACITY;
        if (count == CAPACITY)
            ++lost;
        else
            ++count;
    }
    port_restore(prior);
}

void trace_mark(const char *event, int task, uint32_t value)
{
    uint32_t prior = port_lock();
    trace_event(port_us(), event, task, value);
    port_restore(prior);
}

/* Call before arming the scenario so SysTick and the timebase are live. */
void trace_calibrate(void)
{
    uint32_t previous = port_us();
    for (unsigned i = 0; i < 1024; ++i) {
        uint32_t now = port_us();
        uint32_t delta = now - previous;
        if (delta && (!observed_step || delta < observed_step))
            observed_step = delta;
        previous = now;
    }
    for (unsigned i = 0; i < CALIBRATION_CALLS; ++i) {
        uint32_t prior = port_lock();
        uint32_t start = port_us();
        trace_mark("CALIBRATION", -1, i);
        overhead_total += port_us() - start;
        port_restore(prior);
    }
}

static char *append(char *out, const char *text)
{
    while (*text)
        *out++ = *text++;
    return out;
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

uint32_t trace_dump(void)
{
    uint32_t prior = port_lock();
    frozen = true;
    uint32_t index = (next + CAPACITY - count) % CAPACITY;
    port_restore(prior);

    char line[112];
    char *out = append(line, "TRACE BEGIN count=");
    out = number(out, count);
    out = append(out, " lost=");
    out = number(out, lost);
    out = append(out, " observed_step_us=");
    out = number(out, observed_step);
    out = append(out, " overhead_total_us=");
    out = number(out, overhead_total);
    out = append(out, " overhead_n=");
    *number(out, CALIBRATION_CALLS) = '\0';
    port_line(line);
    port_line("us,event,task,value");
    for (uint32_t i = 0; i < count; ++i) {
        const record_t *record = &ring[index];
        out = number(line, record->us);
        *out++ = ',';
        out = append(out, record->name);
        *out++ = ',';
        unsigned task = (unsigned)record->task;
        if (record->task < 0) {
            *out++ = '-';
            task = 0u - task;
        }
        out = number(out, task);
        *out++ = ',';
        *number(out, record->value) = '\0';
        port_line(line);
        index = (index + 1) % CAPACITY;
    }
    port_line("TRACE END");
    return lost;
}
