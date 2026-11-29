#include "rtos.h"

enum {
    NO_TASK = -1,
    IDLE_TASK = 0,
    TASK_LIMIT = 16,
    MIN_STACK_WORDS = 32,
    IDLE_STACK_WORDS = 128
};

#define STACK_FILL UINT32_C(0xA5A5A5A5)
#define STACK_CANARY UINT32_C(0xC0DEF00D)

typedef enum {
    TASK_READY,
    TASK_RUNNING,
    TASK_SLEEPING,
    TASK_BLOCKED
} task_state_t;

typedef struct {
    uint32_t *sp;
    uint32_t *stack;
    uint32_t *stack_end;
    size_t stack_peak;
    uint32_t wake_tick;
    int next;
    uint8_t priority;
    task_state_t state;
} task_t;

static task_t tasks[TASK_LIMIT];
static _Alignas(8) uint32_t idle_stack[IDLE_STACK_WORDS];
static int task_count;
static int current;
static int ready;
static int blocked;
static uint32_t tick_count;

static void event(const char *name, int id, uint32_t value)
{
    trace_event(port_us(), name, id, value);
}

static void idle(void *arg)
{
    (void)arg;
    for (;;) {
    }
}

/* Valid when the two ticks are separated by less than half the counter range. */
static bool deadline_reached(uint32_t now, uint32_t deadline)
{
    return now - deadline < UINT32_C(0x80000000);
}

/* Insert after tasks of equal priority to preserve FIFO order. */
static void insert_by_priority(int *head, int id)
{
    int *link = head;
    while (*link != NO_TASK && tasks[*link].priority >= tasks[id].priority) {
        link = &tasks[*link].next;
    }
    tasks[id].next = *link;
    *link = id;
}

static void make_ready(int id)
{
    tasks[id].state = TASK_READY;
    if (id != IDLE_TASK) {
        insert_by_priority(&ready, id);
    }
    event("READY", id, 0);
}

static bool should_preempt(void)
{
    return current != NO_TASK && ready != NO_TASK &&
           (current == IDLE_TASK || tasks[ready].priority > tasks[current].priority);
}

static size_t stack_used(const task_t *task)
{
    /* The saved frame bounds the scan even if a frame word equals STACK_FILL. */
    const uint32_t *word = task->stack + 1;
    while (word < task->sp && *word == STACK_FILL) {
        ++word;
    }
    return (size_t)(task->stack_end - word);
}

static void update_stack_peak(int id)
{
    task_t *task = &tasks[id];
    const bool fault = task->stack[0] != STACK_CANARY ||
                       (uintptr_t)task->sp <= (uintptr_t)task->stack ||
                       (uintptr_t)task->sp >= (uintptr_t)task->stack_end ||
                       ((uintptr_t)task->sp & 7u) != 0;
    const size_t used = fault ? (size_t)(task->stack_end - task->stack) : stack_used(task);
    if (used > task->stack_peak) {
        task->stack_peak = used;
        event("STACK_USED", id, (uint32_t)(used * sizeof(uint32_t)));
    }
    if (fault) {
        /* A damaged task stack must never be restored by exception return. */
        for (;;) {
        }
    }
}

static int create_task(void (*entry)(void *), void *arg, uint8_t priority,
                       uint32_t *stack, size_t words)
{
    if (task_count == TASK_LIMIT || entry == NULL || stack == NULL ||
        ((uintptr_t)stack % _Alignof(uint32_t)) != 0 ||
        words < MIN_STACK_WORDS || words > UINT32_MAX / sizeof(*stack)) {
        return NO_TASK;
    }

    uint32_t *end = stack + words;
    if (((uintptr_t)end & 7u) != 0) {
        --end;
    }
    stack[0] = STACK_CANARY;
    for (uint32_t *word = stack + 1; word < end; ++word) {
        *word = STACK_FILL;
    }

    const int id = task_count++;
    tasks[id] = (task_t){
        .sp = port_stack(end, entry, arg),
        .stack = stack,
        .stack_end = end,
        .next = NO_TASK,
        .priority = priority
    };
    update_stack_peak(id);
    make_ready(id);
    return id;
}

void os_init(void)
{
    const uint32_t prior = port_lock();
    task_count = 0;
    tick_count = 0;
    current = NO_TASK;
    ready = NO_TASK;
    blocked = NO_TASK;
    (void)create_task(idle, NULL, 0, idle_stack, IDLE_STACK_WORDS);
    port_restore(prior);
}

int os_create(void (*entry)(void *), void *arg, uint8_t priority,
              uint32_t *stack, size_t words)
{
    const uint32_t prior = port_lock();
    const int id = create_task(entry, arg, priority, stack, words);
    if (id != NO_TASK && should_preempt()) {
        port_pend();
    }
    port_restore(prior);
    return id;
}

void os_start(void)
{
    port_start();
}

uint32_t os_ticks(void)
{
    const uint32_t prior = port_lock();
    const uint32_t now = tick_count;
    port_restore(prior);
    return now;
}

void os_sleep_until(uint32_t absolute_tick)
{
    const uint32_t prior = port_lock();
    if (current != NO_TASK && !deadline_reached(tick_count, absolute_tick)) {
        tasks[current].wake_tick = absolute_tick;
        tasks[current].state = TASK_SLEEPING;
        port_pend();
    }
    port_restore(prior);
}

void os_tick_isr(void)
{
    const uint32_t prior = port_lock();
    ++tick_count;
    for (int id = 1; id < task_count; ++id) {
        if (tasks[id].state == TASK_SLEEPING &&
            deadline_reached(tick_count, tasks[id].wake_tick)) {
            make_ready(id);
        }
    }
    if (should_preempt()) {
        port_pend();
    }
    port_restore(prior);
}

uint32_t *os_switch(uint32_t *saved_sp)
{
    const uint32_t prior = port_lock();
    if (current != NO_TASK) {
        task_t *task = &tasks[current];
        task->sp = saved_sp;
        update_stack_peak(current);

        if (task->state == TASK_RUNNING) {
            if (!should_preempt()) {
                port_restore(prior);
                return saved_sp;
            }
            if (current == IDLE_TASK) {
                event("IDLE_OUT", current, 0);
            }
            make_ready(current);
        }
    }

    current = ready == NO_TASK ? IDLE_TASK : ready;
    if (current != IDLE_TASK) {
        ready = tasks[current].next;
    }
    tasks[current].next = NO_TASK;
    tasks[current].state = TASK_RUNNING;
    event("RUN", current, 0);
    if (current == IDLE_TASK) {
        event("IDLE_IN", current, 0);
    }

    uint32_t *const sp = tasks[current].sp;
    port_restore(prior);
    return sp;
}

void os_q_init(os_queue_t *q, uint8_t item_bytes)
{
    const uint32_t prior = port_lock();
    q->head = 0;
    q->count = 0;
    q->size = item_bytes <= sizeof(q->data[0]) ? item_bytes : 0;
    port_restore(prior);
}

bool os_send(os_queue_t *q, const void *item)
{
    const uint8_t *bytes = item;
    const uint32_t prior = port_lock();
    const size_t capacity = sizeof(q->data) / sizeof(q->data[0]);
    if (q == NULL || item == NULL || q->count == capacity || q->size == 0) {
        port_restore(prior);
        return false;
    }

    const size_t tail = (q->head + q->count) % capacity;
    for (size_t i = 0; i < q->size; ++i) {
        q->data[tail][i] = bytes[i];
    }
    ++q->count;
    port_restore(prior);
    return true;
}

bool os_recv(os_queue_t *q, void *out)
{
    uint8_t *bytes = out;
    const uint32_t prior = port_lock();
    const size_t capacity = sizeof(q->data) / sizeof(q->data[0]);
    if (q == NULL || out == NULL || q->count == 0) {
        port_restore(prior);
        return false;
    }

    for (size_t i = 0; i < q->size; ++i) {
        bytes[i] = q->data[q->head][i];
    }
    q->head = (uint8_t)((q->head + 1u) % capacity);
    --q->count;
    port_restore(prior);
    return true;
}

void os_mutex_init(os_mutex_t *m)
{
    const uint32_t prior = port_lock();
    m->owner = NO_TASK;
    m->waiters = 0;
    port_restore(prior);
}

void os_lock(os_mutex_t *m)
{
    const uint32_t prior = port_lock();
    if (current == NO_TASK) {
        port_restore(prior);
        return;
    }
    if (m->owner == NO_TASK) {
        m->owner = current;
    } else {
        m->waiters |= UINT32_C(1) << current;
        tasks[current].state = TASK_BLOCKED;
        insert_by_priority(&blocked, current);
        port_pend();
    }
    port_restore(prior);
}

bool os_unlock(os_mutex_t *m)
{
    const uint32_t prior = port_lock();
    if (current == NO_TASK || m->owner != current) {
        port_restore(prior);
        return false;
    }

    m->owner = NO_TASK;
    if (m->waiters != 0) {
        int *link = &blocked;
        while ((m->waiters & (UINT32_C(1) << *link)) == 0) {
            link = &tasks[*link].next;
        }

        /* Transfer ownership before making the waiter eligible to run. */
        const int next_owner = *link;
        *link = tasks[next_owner].next;
        m->waiters &= ~(UINT32_C(1) << next_owner);
        m->owner = next_owner;
        make_ready(next_owner);
        if (should_preempt()) {
            port_pend();
        }
    }
    port_restore(prior);
    return true;
}
