#define _XOPEN_SOURCE 700

#include "rtos.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>

enum { HOST_TASKS = 16, HOST_STACK_BYTES = 64 * 1024, TEST_WORDS = 64 };
static struct {
    ucontext_t context;
    _Alignas(16) unsigned char stack[HOST_STACK_BYTES];
    uint32_t *sp;
    void (*entry)(void *);
    void *arg;
} host_tasks[HOST_TASKS];

static int host_count, active;
static uint32_t primask, clock_us;
static bool pending, dispatching, expect_stack_fault;
static unsigned idle_in, idle_out;
static unsigned ready_events[HOST_TASKS], run_events[HOST_TASKS];
static uint32_t stack_bytes[HOST_TASKS];
static _Alignas(8) uint32_t test_stacks[HOST_TASKS - 1][TEST_WORDS];

static void run_task(int id)
{
    host_tasks[id].entry(host_tasks[id].arg);
    assert(!"task returned");
}

uint32_t *port_stack(uint32_t *end, void (*entry)(void *), void *arg)
{
    assert((uintptr_t)end % 8 == 0);
    assert(host_count < HOST_TASKS);
    const int id = host_count++;
    host_tasks[id].sp = end - 16;
    host_tasks[id].entry = entry;
    host_tasks[id].arg = arg;

    if (id != 0) {
        assert(getcontext(&host_tasks[id].context) == 0);
        host_tasks[id].context.uc_stack.ss_sp = host_tasks[id].stack;
        host_tasks[id].context.uc_stack.ss_size = sizeof(host_tasks[id].stack);
        host_tasks[id].context.uc_link = NULL;
        makecontext(&host_tasks[id].context, (void (*)(void))run_task, 1, id);
    }
    return host_tasks[id].sp;
}

static void dispatch(uint32_t *sp)
{
    const int old = active;
    int next = 0;
    while (next < host_count && host_tasks[next].sp != sp) {
        ++next;
    }
    assert(next < host_count);
    dispatching = false;
    active = next;
    if (old != next) {
        assert(swapcontext(&host_tasks[old].context, &host_tasks[next].context) == 0);
    }
}

void port_start(void)
{
    dispatching = true;
    dispatch(os_switch(NULL));
}

void port_pend(void)
{
    pending = true;
}

uint32_t port_lock(void)
{
    const uint32_t prior = primask;
    primask = 1;
    return prior;
}

void port_restore(uint32_t prior)
{
    primask = prior;
    if (primask == 0 && pending && !dispatching) {
        pending = false;
        dispatching = true;
        dispatch(os_switch(host_tasks[active].sp));
    }
}

uint32_t port_us(void)
{
    return clock_us++;
}

void trace_event(uint32_t us, const char *event, int task, uint32_t value)
{
    assert(us + 1 == clock_us);
    assert(task >= 0 && task < HOST_TASKS);
    if (strcmp(event, "IDLE_IN") == 0) {
        assert(task == 0);
        ++idle_in;
    } else if (strcmp(event, "IDLE_OUT") == 0) {
        assert(task == 0);
        ++idle_out;
    } else if (strcmp(event, "READY") == 0) {
        ++ready_events[task];
    } else if (strcmp(event, "RUN") == 0) {
        assert(ready_events[task] > run_events[task]);
        ++run_events[task];
    } else {
        assert(strcmp(event, "STACK_USED") == 0);
        assert(value > stack_bytes[task]);
        stack_bytes[task] = value;
        if (expect_stack_fault && task == 1 && value == TEST_WORDS * sizeof(uint32_t)) {
            puts("PASS overwritten canary saturates STACK_USED");
            exit(EXIT_SUCCESS);
        }
    }
}

static void reset(void)
{
    host_count = active = 0;
    primask = clock_us = 0;
    pending = dispatching = false;
    idle_in = idle_out = 0;
    memset(ready_events, 0, sizeof(ready_events));
    memset(run_events, 0, sizeof(run_events));
    memset(stack_bytes, 0, sizeof(stack_bytes));
    os_init();
}

static int create(void (*entry)(void *), void *arg, uint8_t priority)
{
    const int expected_id = host_count;
    const int id = os_create(entry, arg, priority, test_stacks[expected_id - 1], TEST_WORDS);
    assert(id == expected_id);
    return id;
}

static void advance_tick(void)
{
    const uint32_t prior = port_lock();
    os_tick_isr();
    port_restore(prior);
}

static void park(void)
{
    os_sleep_until(os_ticks() + 100);
    assert(!"parked task resumed");
}

static void test_queue(void)
{
    os_queue_t q = {0};
    uint8_t item[16];
    uint8_t out[16];
    os_q_init(&q, sizeof(item));
    memset(out, 0xCC, sizeof(out));
    const os_queue_t empty = q;
    assert(!os_recv(&q, out));
    assert(memcmp(&q, &empty, sizeof(q)) == 0);
    for (size_t i = 0; i < sizeof(out); ++i) {
        assert(out[i] == 0xCC);
    }

    for (uint8_t n = 0; n < 8; ++n) {
        memset(item, n, sizeof(item));
        assert(os_send(&q, item));
    }
    const os_queue_t full = q;
    memset(item, 0xCC, sizeof(item));
    assert(!os_send(&q, item));
    assert(memcmp(&q, &full, sizeof(q)) == 0);

    for (uint8_t n = 0; n < 12; ++n) {
        assert(os_recv(&q, out));
        for (size_t i = 0; i < sizeof(out); ++i) {
            assert(out[i] == n);
        }
        if (n < 4) {
            memset(item, n + 8, sizeof(item));
            assert(os_send(&q, item));
        }
    }
    assert(!os_recv(&q, out));
    assert(out[0] == 11);

    os_q_init(&q, 17);
    assert(!os_send(&q, item));
    os_q_init(&q, 1);
    out[1] = 0xCC;
    assert(os_send(&q, item));
    assert(os_recv(&q, out));
    assert(out[0] == item[0] && out[1] == 0xCC);

    const uint32_t outer = port_lock();
    const uint32_t inner = port_lock();
    assert(os_send(&q, item) && primask == 1);
    port_restore(inner);
    assert(primask == 1);
    port_restore(outer);
    assert(primask == 0);
    puts("PASS queue empty/full/wrap, copy widths and nested critical sections");
}

static unsigned stage;
static bool peer_ran;

static void high(void *arg)
{
    assert(arg == &stage);
    assert(stage == 0 && os_ticks() == 0);
    os_sleep_until(UINT32_MAX);
    assert(os_ticks() == 0);
    stage = 1;
    os_sleep_until(2);
    assert(os_ticks() == 2 && stage == 2);
    stage = 3;
    os_sleep_until(4);
    assert(os_ticks() == 4 && stage == 6);
    stage = 7;
    park();
}

static void new_high(void *arg)
{
    (void)arg;
    assert(stage == 3);
    stage = 4;
    park();
}

static void low(void *arg)
{
    (void)arg;
    assert(stage == 1);
    test_stacks[0][8] = 0; /* Simulate an older frame writing below the saved SP. */
    advance_tick();
    assert(stage == 1);
    stage = 2;
    advance_tick();
    assert(stage == 3 && peer_ran);
    assert(stack_bytes[1] == (TEST_WORDS - 8) * sizeof(uint32_t));
    assert(create(new_high, NULL, UINT8_MAX) == 4);
    assert(stage == 4);
    stage = 6;
    park();
}

static void peer(void *arg)
{
    (void)arg;
    assert(stage == 3 && !peer_ran);
    peer_ran = true;
    park();
}

static void test_scheduler(void)
{
    reset();
    stage = 0;
    peer_ran = false;
    assert(create(low, NULL, 0) == 1);
    assert(create(peer, NULL, 0) == 2);
    assert(create(high, &stage, 2) == 3);
    os_start();
    assert(stage == 6 && idle_in == 1 && idle_out == 0);
    assert(run_events[1] == 3 && run_events[2] == 1 && run_events[3] == 2);
    assert(stack_bytes[1] == (TEST_WORDS - 8) * sizeof(uint32_t));
    assert(stack_bytes[2] == 16 * sizeof(uint32_t));
    advance_tick();
    assert(stage == 6 && idle_in == 1 && idle_out == 0);
    advance_tick();
    assert(stage == 7 && idle_in == 2 && idle_out == 1);
    puts("PASS FIFO, sleep/wake, idle, higher-priority dispatch and stack trace");
}

static os_mutex_t mutex;

static void waiter(void *arg)
{
    const int id = *(const int *)arg;
    os_sleep_until(id == 4 ? 2 : 1);
    assert(mutex.owner == 1);
    const uint32_t before = mutex.waiters;
    assert(!os_unlock(&mutex));
    assert(mutex.owner == 1 && mutex.waiters == before);
    os_lock(&mutex);
    assert(mutex.owner == id);
    assert((mutex.waiters & (UINT32_C(1) << id)) == 0);
    assert(stage == (id == 4 ? 1u : id == 2 ? 2u : 3u));
    ++stage;
    assert(os_unlock(&mutex));
    park();
}

static void owner(void *arg)
{
    (void)arg;
    assert(stage == 0 && mutex.owner == -1);
    os_lock(&mutex);
    assert(mutex.owner == 1);
    advance_tick();
    assert(stage == 0 && mutex.waiters == 0x0C);
    advance_tick();
    assert(stage == 0 && mutex.waiters == 0x1C);
    stage = 1;
    assert(os_unlock(&mutex));
    assert(stage == 4 && mutex.owner == -1 && mutex.waiters == 0);
    assert(!os_unlock(&mutex));
    stage = 5;
    park();
}

static void test_mutex(void)
{
    reset();
    stage = 0;
    int ids[] = {2, 3, 4};
    os_mutex_init(&mutex);
    assert(!os_unlock(&mutex));
    assert(create(owner, NULL, 1) == 1);
    assert(create(waiter, &ids[0], 2) == 2);
    assert(create(waiter, &ids[1], 2) == 3);
    assert(create(waiter, &ids[2], 3) == 4);
    os_start();
    assert(stage == 5 && idle_in == 1);
    puts("PASS mutex wrong owner, blocking, priority/FIFO handoff and preemption");
}

static void test_task_limits(void)
{
    reset();
    assert(os_create(NULL, NULL, 1, test_stacks[0], TEST_WORDS) == -1);
    assert(os_create(low, NULL, 1, NULL, TEST_WORDS) == -1);
    assert(os_create(low, NULL, 1, test_stacks[0], 31) == -1);
    assert(os_create(low, NULL, 1, test_stacks[0], 32) == 1);
    assert(os_create(low, NULL, 1, test_stacks[1], TEST_WORDS - 1) == 2);
    while (host_count < HOST_TASKS) {
        create(low, NULL, 1);
    }
    assert(os_create(low, NULL, 1, test_stacks[0], TEST_WORDS) == -1);
    puts("PASS initialization, stack alignment and task limits");
}

static void corrupt_canary(void *arg)
{
    (void)arg;
    test_stacks[0][0] = 0;
    park();
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "stack-fault") == 0) {
        reset();
        expect_stack_fault = true;
        assert(create(corrupt_canary, NULL, 1) == 1);
        os_start();
        return EXIT_FAILURE;
    }

    test_queue();
    test_scheduler();
    test_mutex();
    test_task_limits();
}
