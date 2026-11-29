.syntax unified
.cpu cortex-m3
.thumb
.section .vectors,"a"
.word _msp,reset_handler
.rept 9
.word fault_handler
.endr
.word svc_handler,fault_handler,0,pendsv_handler,systick_handler
.text
.thumb_func
.global port_start
port_start:
  svc #0
  b .
.thumb_func
svc_handler:
  cpsid i
  movs r0,#0
  bl os_switch
  ldmia r0!,{r4-r11}
  msr psp,r0
  ldr r1,=0xe000e010
  movs r2,#7
  str r2,[r1]
  cpsie i
  ldr lr,=0xfffffffd
  bx lr
.thumb_func
pendsv_handler:
  cpsid i
  push {r0,lr}
  bl switch_begin
  mrs r0,psp
  stmdb r0!,{r4-r11}
  bl os_switch
  ldmia r0!,{r4-r11}
  msr psp,r0
  bl switch_end
  pop {r0,lr}
  cpsie i
  bx lr
