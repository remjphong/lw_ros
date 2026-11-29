.syntax unified
.cpu cortex-m3
.thumb

.section .text.port_start, "ax", %progbits
.global port_start
.thumb_func
port_start:
    /* SVC must be able to activate. This call never returns to boot code. */
    cpsie i
    svc #0
    b Default_Handler

.section .text.SVC_Handler, "ax", %progbits
.global SVC_Handler
.thumb_func
SVC_Handler:
    cpsid i
    movs r0, #0
    bl os_switch
    ldmia r0!, {r4-r11}
    msr psp, r0
    bl port_enable_kernel_tick
    /* The call above preserves the newly loaded r4-r11 by AAPCS. */
    ldr r0, =__msp_top
    msr msp, r0
    ldr lr, =0xfffffffd      /* Thread mode, PSP, basic hardware frame */
    cpsie i
    bx lr

.section .text.PendSV_Handler, "ax", %progbits
.global PendSV_Handler
.thumb_func
PendSV_Handler:
    cpsid i
    push {r0, lr}            /* Keep MSP aligned and preserve EXC_RETURN. */
    bl port_switch_begin
    mrs r0, psp
    stmdb r0!, {r4-r11}
    bl os_switch
    push {r0, r1}            /* Save the next stack pointer across the hook. */
    bl port_switch_end
    pop {r0, r1}
    ldmia r0!, {r4-r11}
    msr psp, r0
    pop {r0, lr}
    cpsie i
    bx lr
