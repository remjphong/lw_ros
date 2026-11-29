#include "rtos.h"

enum { TASK_LIMIT = 16, IDLE_WORDS = 128 };
enum state { READY, RUNNING, SLEEPING, BLOCKED };
struct task {
    uint32_t *sp, *bottom, *top;
    uint32_t wake, order;
    uint8_t priority;
    enum state state;
};
static struct task tasks[TASK_LIMIT];
static int count, current;
static uint32_t tick, serial;
static _Alignas(8) uint32_t idle_stack[IDLE_WORDS];
static const uint32_t fill = 0xa5a5a5a5u;

static void event(const char *name, int id, uint32_t value) {
    trace_event(port_us(), name, id, value);
}
static void ready(int id) {
    tasks[id].state = READY;
    tasks[id].order = serial++;
    event("READY", id, 0);
}
static bool preferred(int id, int other) {
    return other < 0 || tasks[id].priority > tasks[other].priority ||
        (tasks[id].priority == tasks[other].priority &&
         (int32_t)(tasks[id].order - tasks[other].order) < 0);
}
static void preempt(int id) {
    if (current >= 0 && tasks[id].priority > tasks[current].priority)
        port_pend();
}
static void idle(void *unused) {
    (void)unused;
    for (;;) {}
}
void os_init(void) {
    tick = serial = 0;
    count = 0;
    current = -1;
    os_create(idle, NULL, 0, idle_stack, IDLE_WORDS);
}
int os_create(void (*entry)(void *), void *arg, uint8_t priority, uint32_t *stack, size_t words) {
    if (!entry || !stack || words < 32 || ((uintptr_t)stack & 3u)) return -1;
    uint32_t prior = port_lock();
    if (count == TASK_LIMIT) {
        port_restore(prior);
        return -1;
    }
    int id = count++;
    uint32_t *top = (uint32_t *)((uintptr_t)(stack + words) & ~(uintptr_t)7);
    struct task *t = &tasks[id];
    t->bottom = stack;
    t->top = top;
    for (uint32_t *p = stack; p < top; ++p) *p = fill;
    t->sp = port_stack(top, entry, arg);
    t->priority = priority;
    ready(id);
    preempt(id);
    port_restore(prior);
    return id;
}
void os_start(void) { port_start(); }
uint32_t os_ticks(void) {
    uint32_t prior = port_lock();
    uint32_t result = tick;
    port_restore(prior);
    return result;
}
void os_sleep_until(uint32_t absolute_tick) {
    uint32_t prior = port_lock();
    if (current >= 0 && (int32_t)(absolute_tick - tick) > 0) {
        tasks[current].state = SLEEPING;
        tasks[current].wake = absolute_tick;
        port_pend();
    }
    port_restore(prior);
}
void os_tick_isr(void) {
    uint32_t prior = port_lock();
    ++tick;
    for (int id = 0; id < count; ++id) {
        if (tasks[id].state == SLEEPING && (int32_t)(tick - tasks[id].wake) >= 0) {
            ready(id);
            preempt(id);
        }
    }
    port_restore(prior);
}
uint32_t *os_switch(uint32_t *saved_sp) {
    uint32_t prior = port_lock();
    int old = current;
    if (old >= 0) {
        struct task *t = &tasks[old];
        t->sp = saved_sp;
        if (t->bottom[0] != fill || (uintptr_t)saved_sp <= (uintptr_t)t->bottom ||
            (uintptr_t)saved_sp >= (uintptr_t)t->top) {
            event("STACK_FAULT", old, 0);
            for (;;) {}
        }
        uint32_t *p = t->bottom + 1;
        while (p < t->top && *p == fill) ++p;
        event("STACK_USED", old, (uint32_t)((t->top - p) * sizeof(*p)));
        if (t->state == RUNNING) ready(old);
    }
    int next = -1;
    for (int id = 0; id < count; ++id)
        if (tasks[id].state == READY && preferred(id, next)) next = id;
    current = next;
    tasks[next].state = RUNNING;
    if (old == 0 && next != 0) event("IDLE_OUT", old, 0);
    if (old != 0 && next == 0) event("IDLE_IN", next, 0);
    event("RUN", next, 0);
    uint32_t *result = tasks[next].sp;
    port_restore(prior);
    return result;
}
void os_q_init(os_queue_t *q, uint8_t item_bytes) {
    q->size = item_bytes <= 16 ? item_bytes : 0;
    q->head = q->count = 0;
}
bool os_send(os_queue_t *q, const void *item) {
    uint32_t prior = port_lock();
    bool ok = q && item && q->size && q->count < 8;
    if (ok) {
        unsigned slot = (q->head + q->count++) % 8;
        for (unsigned i = 0; i < q->size; ++i) q->data[slot][i] = ((const uint8_t *)item)[i];
    }
    port_restore(prior);
    return ok;
}
bool os_recv(os_queue_t *q, void *out) {
    uint32_t prior = port_lock();
    bool ok = q && out && q->size && q->count;
    if (ok) {
        for (unsigned i = 0; i < q->size; ++i) ((uint8_t *)out)[i] = q->data[q->head][i];
        q->head = (q->head + 1) % 8;
        --q->count;
    }
    port_restore(prior);
    return ok;
}
void os_mutex_init(os_mutex_t *m) {
    m->owner = -1;
    m->waiters = 0;
}
void os_lock(os_mutex_t *m) {
    uint32_t prior = port_lock();
    if (m->owner < 0) m->owner = current;
    else {
        m->waiters |= 1u << current;
        tasks[current].state = BLOCKED;
        tasks[current].order = serial++;
        port_pend();
    }
    port_restore(prior);
}
bool os_unlock(os_mutex_t *m) {
    uint32_t prior = port_lock();
    bool ok = current >= 0 && m->owner == current;
    if (ok) {
        int next = -1;
        for (int id = 0; id < count; ++id)
            if ((m->waiters & (1u << id)) && preferred(id, next)) next = id;
        m->owner = next;
        if (next >= 0) {
            m->waiters &= ~(1u << next);
            ready(next);
            preempt(next);
        }
    }
    port_restore(prior);
    return ok;
}
