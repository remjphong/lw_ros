#include "rtos.h"
#include "../robot/trace.h"

static _Alignas(8) uint32_t stacks[4][256];
static os_queue_t input, output;
static uint32_t epoch;
enum { HELLO = 1, WAVE = 2 };

static void sensor(void *arg) {
    (void)arg;
    for (unsigned n=1;n<=30;n++) {
        os_sleep_until(epoch+n);
        trace_mark("POLL",1,n);
        if(n==13) {
            uint32_t message=HELLO;
            trace_mark("HELLO",1,1);
            os_send(&input,&message);
        }
    }
    trace_mark("END",1,0);
    trace_dump();
    port_line("FINISHED");
    for (;;) os_sleep_until(os_ticks()+100);
}
static void controller(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t message;
        if(os_recv(&input,&message) && message==HELLO) {
            trace_mark("DECISION",2,1);
            message=WAVE;
            os_send(&output,&message);
        }
        os_sleep_until(os_ticks()+1);
    }
}
static void motor(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t command;
        if(os_recv(&output,&command) && command==WAVE)
            trace_mark("APPLY",3,1);
        os_sleep_until(os_ticks()+1);
    }
}
static void background(void *arg) {
    (void)arg;
    uint32_t start=os_ticks();
    for (;;) {
        while((int32_t)(os_ticks()-start)<6) __asm volatile("nop");
        start+=10;
        os_sleep_until(start);
    }
}
void robot_main(void) {
    /* Each bounded experiment starts with one host command on UART0. */
    port_line("WAIT_HELLO");
    while(1) {
        if(!(*(volatile uint32_t*)0x4000c018u & 16u) &&
           ((*(volatile uint32_t*)0x4000c000u & 255u)=='H')) break;
    }
    os_init();
    os_q_init(&input,4); os_q_init(&output,4);
    os_create(sensor,0,3,stacks[0],256);
    os_create(controller,0,2,stacks[1],256);
    os_create(motor,0,1,stacks[2],256);
    if(LOAD) os_create(background,0,0,stacks[3],256);
    epoch=os_ticks();
    os_start();
}
