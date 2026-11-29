#ifndef PORT_FIXTURE_H
#define PORT_FIXTURE_H
#include <stdint.h>
void os_tick_isr(void);
void robot_main(void);
void port_pend(void);
void port_line(const char *);
void port_start(void);
uint32_t port_lock(void);
void port_restore(uint32_t);
uint32_t *port_stack(uint32_t *, void (*)(void *), void *);
#endif
