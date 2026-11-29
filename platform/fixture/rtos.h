#ifndef FIXTURE_RTOS_H
#define FIXTURE_RTOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

#endif
