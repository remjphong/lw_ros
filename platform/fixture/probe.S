.syntax unified
.cpu cortex-m3
.thumb
.text
.thumb_func
.global probe
probe:
  adds r1,r0,#4
  mov r4,r1
  mov r5,r1
  mov r6,r1
  mov r7,r1
  mov r8,r1
  mov r9,r1
  mov r10,r1
  mov r11,r1
  ldr r2,=ran
1:
.irp reg,r4,r5,r6,r7,r8,r9,r10,r11
  cmp \reg,r1
  bne 2f
.endr
  str r1,[r2,r0,lsl #2]
  b 1b
2:
  ldr r0,=failure
  bl port_line
  b .
.section .rodata
failure: .asciz "RESULT FAIL r4-r11 corruption"
