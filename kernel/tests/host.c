#include "rtos.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned depth, pends;
static int running;
uint32_t port_lock(void) { return depth++; }
void port_restore(uint32_t prior) { assert(prior + 1 == depth); depth = prior; }
void port_pend(void) { ++pends; }
uint32_t port_us(void) { return 0; }
void port_start(void) {}
uint32_t *port_stack(uint32_t *end, void (*entry)(void *), void *arg) {
    (void)entry;
    (void)arg;
    end[-16] = 0;
    return end - 16;
}
void trace_event(uint32_t us, const char *event, int task, uint32_t value) {
    (void)us;
    (void)value;
    if (!strcmp(event, "RUN")) running = task;
}
static void job(void *arg) { (void)arg; }
int main(void) {
    os_queue_t q;
    os_q_init(&q, 1);
    uint8_t out = 99;
    assert(!os_recv(&q, &out) && out == 99);
    for (uint8_t i = 0; i < 8; ++i) assert(os_send(&q, &i));
    assert(!os_send(&q, &out));
    for (uint8_t i = 0; i < 4; ++i) assert(os_recv(&q, &out) && out == i);
    for (uint8_t i = 8; i < 12; ++i) assert(os_send(&q, &i));
    for (uint8_t i = 4; i < 12; ++i) assert(os_recv(&q, &out) && out == i);
    static _Alignas(8) uint32_t stacks[2][64];
    os_init();
    int low = os_create(job, NULL, 1, stacks[0], 64);
    int high = os_create(job, NULL, 3, stacks[1], 64);
    uint32_t *sp = os_switch(NULL);
    assert(running == high);
    os_sleep_until(2);
    sp = os_switch(sp);
    assert(running == low);
    os_mutex_t m;
    os_mutex_init(&m);
    os_lock(&m);
    unsigned before = pends;
    os_tick_isr();
    assert(pends == before);
    os_tick_isr();
    assert(pends == before + 1);
    sp = os_switch(sp);
    assert(running == high && !os_unlock(&m));
    os_lock(&m);
    sp = os_switch(sp);
    assert(running == low && os_unlock(&m));
    sp = os_switch(sp);
    assert(running == high && m.owner == high && os_unlock(&m));
    assert(depth == 0 && sp != NULL);
    puts("PASS host kernel queue, sleep, priority and mutex");
}
