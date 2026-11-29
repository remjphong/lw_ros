# RobotOS contract v1 (C11)
kernel/include/rtos.h do worker 2 sở hữu. Include stdint.h, stddef.h, stdbool.h. Mọi signature dưới đây là normative.
```c
void os_init(void);
int os_create(void (*entry)(void *), void *arg, uint8_t priority, uint32_t *stack, size_t words);
void os_start(void);
void os_sleep_until(uint32_t absolute_tick);
uint32_t os_ticks(void);
typedef struct { uint8_t data[8][16]; uint8_t head, count, size; } os_queue_t;
void os_q_init(os_queue_t *q, uint8_t item_bytes);
bool os_send(os_queue_t *q, const void *item);
bool os_recv(os_queue_t *q, void *out);
typedef struct { int owner; uint32_t waiters; } os_mutex_t;
void os_mutex_init(os_mutex_t *m);
void os_lock(os_mutex_t *m);
bool os_unlock(os_mutex_t *m);
void os_tick_isr(void);
uint32_t *os_switch(uint32_t *saved_sp);
uint32_t *port_stack(uint32_t *end, void (*entry)(void *), void *arg);
void port_start(void);
void port_pend(void);
uint32_t port_lock(void);
void port_restore(uint32_t prior);
uint32_t port_us(void);
void port_line(const char *line);
void robot_main(void);
```
Reset hoàn thành .data/.bss, UART, timebase rồi gọi robot_main. robot_main gọi os_init/create/start; idle do kernel tạo. port_start kích hoạt tick và SVC; SVC gọi os_switch(NULL) lấy SP đầu tiên; PendSV gọi os_switch(saved_sp). port_stack nhận con trỏ one-past-end. Task không return. Critical section nest được. os_create trả id >=0, lỗi -1. Queue item 1..16 byte, full/empty trả false không thay đổi queue/output; producer/consumer retry bằng sleep, không spin chặn task thấp. Mutex không recursive, unlock sai owner trả false; lock block, unlock đánh thức waiter ưu tiên cao nhất. Tick wrap xử lý bằng so sánh hiệu signed trong nửa chu kỳ.
Trace: robot/ cung cấp void trace_event(uint32_t us,const char *event,int task,uint32_t value); dùng ring tĩnh, bounded, an toàn ISR, không UART trong switch. Dump sau cửa sổ đo: CSV us,event,task,value. Event READY/RUN/SWITCH_BEGIN/SWITCH_END/RELEASE/DONE/IDLE_IN/IDLE_OUT/STACK_USED; task=id, value=sequence cho RELEASE/DONE, stack dùng byte cho STACK_USED. SWITCH_BEGIN/END do platform đánh dấu sát đoạn save/restore, task=-1; RUN/READY do kernel; ghi rõ phần prologue/epilogue không đo. READY đo tại chuyển sang ready, RUN tại dispatch. Báo overflow; run mất trace không dùng để kết luận. Sensor và motor thêm SAMPLE/APPLY cùng sequence.
Build interface: make -C platform SCENARIO=demo|preempt|ipc|load|stress run (mỗi lần chọn scenario phải rebuild đúng). platform truyền -DSCENARIO_<name>=1, link kernel/*.c và robot/*.c, thêm -Ikernel/include (đường dẫn theo repo). Mỗi run tự in RESULT PASS hoặc RESULT FAIL cùng lý do; runner có timeout. Kiểm tra marker và exit status trong harness.