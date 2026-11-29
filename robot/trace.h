#ifndef ROBOT_TRACE_H
#define ROBOT_TRACE_H

#include <stdint.h>

void trace_event(uint32_t us, const char *event, int task, uint32_t value);
void trace_mark(const char *event, int task, uint32_t value);
void trace_calibrate(void);
uint32_t trace_dump(void);

#endif
