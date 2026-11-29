.syntax unified
.cpu cortex-m3
.thumb

.section .text.fixture_spin, "ax", %progbits
.global fixture_spin
.thumb_func
fixture_spin:
    subs r0, r0, #1
    bne fixture_spin
    bx lr

/* Each task keeps different live values in all callee-saved registers.
   The loop has no yield or scheduler call. */
.section .text.fixture_task, "ax", %progbits
.global fixture_task
.thumb_func
fixture_task:
    push {r0, lr}
    sub sp, #16
    mov r1, sp
    str r1, [sp]
    adds r1, r0, #0x40
    str r1, [sp, #4]
    mvn r2, r1
    str r2, [sp, #8]
    add r4, r1, #4
    add r5, r1, #5
    add r6, r1, #6
    add r7, r1, #7
    add r8, r1, #8
    add r9, r1, #9
    add r10, r1, #10
    add r11, r1, #11
    ldr r12, =fixture_selects
    ldr r12, [r12, r0, lsl #2]
1:
    ldr r1, [sp, #16]
    cmp r1, r0
    bne 9f
    ldr r1, [sp]
    mov r2, sp
    cmp r1, r2
    bne 9f
    mrs r2, control
    tst r2, #2
    beq 9f
    adds r1, r0, #0x40
    ldr r2, [sp, #4]
    cmp r1, r2
    bne 9f
    mvn r2, r1
    ldr r3, [sp, #8]
    cmp r2, r3
    bne 9f
    .irp index,4,5,6,7,8,9,10,11
    add r2, r1, #\index
    cmp r\index, r2
    bne 9f
    .endr
    ldr r1, =fixture_selects
    ldr r1, [r1, r0, lsl #2]
    cmp r1, r12
    beq 1b
    add r12, r12, #1
    cmp r1, r12
    bne 9f
    ldr r2, =fixture_checks
    str r1, [r2, r0, lsl #2]
    ldr r1, [r2]
    cmp r1, #17
    blo 1b
    ldr r1, [r2, #4]
    cmp r1, #17
    blo 1b
    bl fixture_preempt_pass
9:
    b fixture_corrupt
