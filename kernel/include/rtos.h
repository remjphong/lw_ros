#ifndef ROBOTOS_RTOS_H
#define ROBOTOS_RTOS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

void os_init(void);
int os_create(void (*entry)(void *), void *arg, uint8_t priority,
              uint32_t *stack, size_t words);
void os_start(void);
void os_sleep_until(uint32_t absolute_tick);
uint32_t os_ticks(void);

typedef struct {
    uint8_t data[8][16];
    uint8_t head, count, size;
} os_queue_t;

void os_q_init(os_queue_t *q, uint8_t item_bytes);
bool os_send(os_queue_t *q, const void *item);
bool os_recv(os_queue_t *q, void *out);

typedef struct {
    int owner;
    uint32_t waiters;
} os_mutex_t;

void os_mutex_init(os_mutex_t *m);
void os_lock(os_mutex_t *m);
bool os_unlock(os_mutex_t *m);

void os_tick_isr(void);
uint32_t *os_switch(uint32_t *saved_sp);

uint32_t *port_stack(uint32_t *end, void (*entry)(void *), void *arg);
void port_start(void);
void port_pend(void);
uint32_t port_lock(void);
void port_restore(uint32_t prior);
uint32_t port_us(void);
void port_line(const char *line);

void robot_main(void);
void trace_event(uint32_t us, const char *event, int task, uint32_t value);

#endif
