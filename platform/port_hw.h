#ifndef PORT_HW_H
#define PORT_HW_H

#include <stdint.h>

#define MMIO32(address) (*(volatile uint32_t *)(address))
#define BOARD_RCC       MMIO32(0x400fe060u)
#define SYST_CSR        MMIO32(0xe000e010u)
#define SYST_RVR        MMIO32(0xe000e014u)
#define SYST_CVR        MMIO32(0xe000e018u)
#define SCB_ICSR        MMIO32(0xe000ed04u)
#define SCB_VTOR        MMIO32(0xe000ed08u)
#define SCB_CCR         MMIO32(0xe000ed14u)
#define SCB_SHPR2       MMIO32(0xe000ed1cu)
#define SCB_SHPR3       MMIO32(0xe000ed20u)

#define BOARD_CLOCK_HZ     12500000u
#define TICK_LOAD          (BOARD_CLOCK_HZ / 1000u - 1u)
#define ICSR_PENDSTSET     (1u << 26)
#define ICSR_PENDSVSET     (1u << 28)

#endif
