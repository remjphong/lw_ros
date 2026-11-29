#include "port_hw.h"
#include "rtos.h"

#define UART_DR   MMIO32(0x4000c000u)
#define UART_FR   MMIO32(0x4000c018u)
#define UART_IBRD MMIO32(0x4000c024u)
#define UART_FBRD MMIO32(0x4000c028u)
#define UART_LCRH MMIO32(0x4000c02cu)
#define UART_CTL  MMIO32(0x4000c030u)

extern const uint32_t port_vectors[];
extern void trace_event(uint32_t us, const char *event, int task, uint32_t value);

static volatile uint32_t milliseconds;
static volatile bool kernel_tick_enabled;

static void uart_put(char ch)
{
    while (UART_FR & (1u << 5)) {
    }
    UART_DR = (uint32_t)(unsigned char)ch;
}

void port_line(const char *line)
{
    while (*line) {
        uart_put(*line++);
    }
    uart_put('\n');
}

void port_boot(void)
{
    SCB_VTOR = (uint32_t)(uintptr_t)port_vectors;
    SCB_CCR |= 1u << 9;      /* STKALIGN */
    SCB_SHPR2 = (SCB_SHPR2 & 0x00ffffffu) | (0x80u << 24);
    SCB_SHPR3 = (0x40u << 24) | (0xffu << 16);
    __asm volatile ("dsb\n isb" ::: "memory");

    UART_CTL = 0;
    UART_IBRD = 6;
    UART_FBRD = 50;          /* 115200 baud at 12.5 MHz */
    UART_LCRH = 0x70;        /* 8N1, FIFOs enabled */
    UART_CTL = 0x301;

    /* QEMU lm3s6965 models SYSCLK as 200 MHz divided by RCC.SYSDIV + 1. */
    if (((BOARD_RCC >> 23) & 0xfu) != 15u) {
        port_line("RESULT FAIL unexpected board clock divider");
        for (;;) {
            __asm volatile ("wfi");
        }
    }

    port_line("BOOT RobotOS Cortex-M3");

    SYST_RVR = TICK_LOAD;
    SYST_CVR = 0;
    SYST_CSR = 7;            /* CPU clock, interrupt enabled, counter enabled */
}

__attribute__((noreturn)) void port_fault(void)
{
    port_line("RESULT FAIL processor fault or unexpected return");
    for (;;) {
        __asm volatile ("wfi");
    }
}

uint32_t port_lock(void)
{
    uint32_t prior;
    __asm volatile ("mrs %0, primask\n cpsid i" : "=r"(prior) :: "memory");
    return prior;
}

void port_restore(uint32_t prior)
{
    __asm volatile ("msr primask, %0" :: "r"(prior) : "memory");
}

uint32_t port_us(void)
{
    uint32_t prior = port_lock();
    uint32_t ms = milliseconds;
    uint32_t before, after, counter;

    /* Resample if the hardware tick arrives during the snapshot. */
    do {
        before = SCB_ICSR & ICSR_PENDSTSET;
        counter = SYST_CVR;
        after = SCB_ICSR & ICSR_PENDSTSET;
    } while (before != after);

    port_restore(prior);
    if (after) {
        ++ms;
    }
    /* Zero is the tick boundary, including immediately after CVR reset. */
    uint32_t cycles = counter == 0 ? 0 : TICK_LOAD + 1u - counter;
    return ms * 1000u + cycles * 2u / 25u;
}

void SysTick_Handler(void)
{
    ++milliseconds;
    if (kernel_tick_enabled) {
        os_tick_isr();
    }
}

void port_enable_kernel_tick(void)
{
    /* Enable the scheduler callback without resetting the guest timebase. */
    kernel_tick_enabled = true;
}

void port_pend(void)
{
    if (kernel_tick_enabled) {
        SCB_ICSR = ICSR_PENDSVSET;
        __asm volatile ("dsb\n isb" ::: "memory");
    }
}

void port_switch_begin(void)
{
    trace_event(port_us(), "SWITCH_BEGIN", -1, 0);
}

void port_switch_end(void)
{
    trace_event(port_us(), "SWITCH_END", -1, 0);
}

uint32_t *port_stack(uint32_t *end, void (*entry)(void *), void *arg)
{
    /* The kernel owns storage, bounds and canaries. */
    uint32_t *sp = (uint32_t *)((uintptr_t)end & ~(uintptr_t)7) - 16;
    for (unsigned i = 0; i < 16; ++i) {
        sp[i] = 0;
    }
    sp[8] = (uint32_t)(uintptr_t)arg;                       /* r0 */
    sp[13] = (uint32_t)(uintptr_t)port_fault;               /* LR */
    sp[14] = (uint32_t)(uintptr_t)entry & ~1u;               /* PC */
    sp[15] = 1u << 24;                                     /* xPSR.T */
    return sp;
}
