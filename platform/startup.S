.syntax unified
.cpu cortex-m3
.thumb

.section .vectors, "a", %progbits
.balign 256
.global port_vectors
port_vectors:
    .word __msp_top
    .word Reset_Handler
    .rept 5                  /* NMI, HardFault, MemManage, BusFault, UsageFault */
    .word Default_Handler
    .endr
    .space 16, 0             /* Reserved exceptions 7..10 */
    .word SVC_Handler
    .word Default_Handler    /* DebugMonitor */
    .word 0                  /* Reserved */
    .word PendSV_Handler
    .word SysTick_Handler
    .rept 43                 /* lm3s6965 external IRQs 0..42 */
    .word Default_Handler
    .endr

.section .text.Reset_Handler, "ax", %progbits
.global Reset_Handler
.thumb_func
Reset_Handler:
    cpsid i
    ldr r0, =__data_load
    ldr r1, =__data_start
    ldr r2, =__data_end
1:
    cmp r1, r2
    bhs 2f
    ldr r3, [r0], #4
    str r3, [r1], #4
    b 1b
2:
    ldr r1, =__bss_start
    ldr r2, =__bss_end
    movs r3, #0
3:
    cmp r1, r2
    bhs 4f
    str r3, [r1], #4
    b 3b
4:
    bl port_boot
    cpsie i
    bl robot_main
    b Default_Handler

.section .text.Default_Handler, "ax", %progbits
.global Default_Handler
.thumb_func
Default_Handler:
    bl port_fault
