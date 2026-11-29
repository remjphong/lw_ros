#include "rtos.h"
#include "trace.h"

#ifndef SCENARIO_demo
#define SCENARIO_demo 0
#endif
#ifndef SCENARIO_preempt
#define SCENARIO_preempt 0
#endif
#ifndef SCENARIO_ipc
#define SCENARIO_ipc 0
#endif
#ifndef SCENARIO_load
#define SCENARIO_load 0
#endif
#ifndef SCENARIO_stress
#define SCENARIO_stress 0
#endif

#if (SCENARIO_demo + SCENARIO_preempt + SCENARIO_ipc + SCENARIO_load + SCENARIO_stress) != 1
#error "Select one RobotOS scenario"
#endif

enum { STACK_WORDS = 256 };
static _Alignas(8) uint32_t stacks[4][STACK_WORDS];
static unsigned task_count;

static void finish(const char *reason)
{
    uint32_t lost = trace_dump();
    if (reason)
        port_line(reason);
    else if (lost)
        port_line("RESULT FAIL trace overflow");
    else
        port_line("RESULT PASS");

    for (;;)
        os_sleep_until(os_ticks() + 1000);
}

static int create(void (*entry)(void *), uint8_t priority)
{
    int id = os_create(entry, NULL, priority, stacks[task_count], STACK_WORDS);
    if (id < 0)
        finish("RESULT FAIL os_create");
    ++task_count;
    return id;
}

#if SCENARIO_demo || SCENARIO_load || SCENARIO_stress

enum {
    PERIOD = 20, PIPELINE_JOBS = 10, WINDOW_TICKS = 220, POLL_TICKS = 5,
    TICK_US = 1000
};
typedef struct {
    uint32_t seq;
    int32_t value;
} packet_t;

static os_queue_t sensor_queue, motor_queue;
static os_mutex_t snapshot_lock;
static packet_t motor_snapshot;
static int sensor_id, controller_id, motor_id;
static uint32_t sample_count, applied_count;
static const char * volatile pipeline_error;

/* Independent table of saturation(3 * input + 7, -80, 80). */
static const int32_t inputs[PIPELINE_JOBS] = {-30, 0, 12, 31, -9, 4, 25, -29, 43, -1};
static const struct { int32_t sample, command; } oracle[PIPELINE_JOBS] = {
    {-30, -80}, {0, 7}, {12, 43}, {31, 80}, {-9, -20},
    {4, 19}, {25, 80}, {-29, -80}, {43, 80}, {-1, 4},
};

static void send_with_retry(os_queue_t *queue, const packet_t *packet)
{
    while (!os_send(queue, packet))
        os_sleep_until(os_ticks() + 1);
}

static void receive_with_retry(os_queue_t *queue, packet_t *packet)
{
    while (!os_recv(queue, packet))
        os_sleep_until(os_ticks() + POLL_TICKS);
}

static void controller(void *arg)
{
    (void)arg;
    uint32_t expected_seq = 0;
    for (;;) {
        packet_t packet;
        receive_with_retry(&sensor_queue, &packet);
        trace_mark("STAGE_BEGIN", controller_id, packet.seq);
        int32_t input = packet.value;
        if (expected_seq >= PIPELINE_JOBS || packet.seq != expected_seq ||
            input != oracle[expected_seq].sample) {
            pipeline_error = "RESULT FAIL controller sequence or oracle mismatch";
            continue;
        }
        ++expected_seq;
        int32_t command = 3 * input + 7;
        if (command < -80)
            command = -80;
        if (command > 80)
            command = 80;
        packet.value = command;
        send_with_retry(&motor_queue, &packet);
        trace_mark("STAGE_END", controller_id, packet.seq);
    }
}

static void motor(void *arg)
{
    (void)arg;
    for (;;) {
        packet_t packet;
        receive_with_retry(&motor_queue, &packet);
        trace_mark("STAGE_BEGIN", motor_id, packet.seq);
        if (applied_count >= PIPELINE_JOBS || packet.seq != applied_count ||
            packet.value != oracle[applied_count].command) {
            pipeline_error = "RESULT FAIL motor sequence or oracle mismatch";
            continue;
        }
        os_lock(&snapshot_lock);
        motor_snapshot = packet;
        ++applied_count;
        uint32_t prior = port_lock();
        uint32_t now = port_us();
        trace_event(now, "APPLY", motor_id, packet.seq);
        trace_event(now, "MOTOR_VALUE", motor_id, (uint32_t)packet.value);
        trace_event(now, "STAGE_END", motor_id, packet.seq);
        trace_event(now, "DONE", motor_id, packet.seq);
        port_restore(prior);
        if (!os_unlock(&snapshot_lock))
            pipeline_error = "RESULT FAIL motor snapshot unlock";
    }
}

static void sensor(void *arg)
{
    (void)arg;
    trace_calibrate();
    /* Bracket a SysTick transition in guest time to map the absolute schedule. */
    uint32_t prior = port_lock();
    uint32_t previous_tick = os_ticks();
    uint32_t previous_us = port_us();
    port_restore(prior);
    uint32_t tick, now;
    for (;;) {
        prior = port_lock();
        tick = os_ticks();
        now = port_us();
        port_restore(prior);
        if (tick - previous_tick == 1 && now - previous_us < TICK_US)
            break;
        previous_tick = tick;
        previous_us = now;
    }
    trace_mark("ANCHOR_SPAN", sensor_id, now - previous_us);

    const uint32_t start_tick = tick + 10;
    /* port_us() advances its millisecond epoch at SysTick. Align the tick
       observation to that epoch even if the ISR resumed the task mid-tick. */
    const uint32_t start_us = now - now % TICK_US + 10 * TICK_US;
    const uint32_t end_tick = start_tick + WINDOW_TICKS;
    trace_mark("WINDOW_START", sensor_id, start_us);
    trace_mark("WINDOW_END", sensor_id, start_us + WINDOW_TICKS * TICK_US);

    for (uint32_t seq = 0; seq < PIPELINE_JOBS; ++seq) {
        os_sleep_until(start_tick + seq * PERIOD);
        trace_mark("RELEASE", sensor_id, seq);
        trace_mark("STAGE_BEGIN", sensor_id, seq);
        packet_t packet = {seq, inputs[seq]};
        trace_mark("SAMPLE", sensor_id, seq);
        ++sample_count;
        send_with_retry(&sensor_queue, &packet);
        trace_mark("STAGE_END", sensor_id, seq);
    }
    os_sleep_until(end_tick + 2);
    os_lock(&snapshot_lock);
    packet_t final = motor_snapshot;
    uint32_t final_count = applied_count;
    if (!os_unlock(&snapshot_lock))
        pipeline_error = "RESULT FAIL sensor snapshot unlock";
    trace_mark("SAMPLES", sensor_id, sample_count);
    trace_mark("APPLIED", motor_id, final_count);
    trace_mark("DROPPED", motor_id, sample_count - final_count);
    const char *reason = pipeline_error;
    if (!reason && (final_count != PIPELINE_JOBS || final.seq != PIPELINE_JOBS - 1 ||
                    final.value != oracle[PIPELINE_JOBS - 1].command))
        reason = "RESULT FAIL pipeline incomplete";
    finish(reason);
}

#if SCENARIO_load || SCENARIO_stress
static void background_load(void *arg)
{
    (void)arg;
    const uint32_t busy_ticks = SCENARIO_stress ? 6 : 2;
    uint32_t next = os_ticks();
    volatile uint32_t work = 1;
    for (;;) {
        uint32_t start = os_ticks();
        while ((uint32_t)(os_ticks() - start) < busy_ticks)
            work = work * 1664525u + 1013904223u;
        next += 10;
        os_sleep_until(next);
    }
}
#endif
#endif

#if SCENARIO_preempt
static int high_id, low_id;
static volatile bool low_active, high_ran;
static uint32_t wake_tick;

static void preempt_high(void *arg)
{
    (void)arg;
    trace_calibrate();
    wake_tick = os_ticks() + 5;
    trace_mark("HIGH_SLEEP", high_id, wake_tick);
    os_sleep_until(wake_tick);
    high_ran = low_active && (int32_t)(os_ticks() - wake_tick) >= 0;
    trace_mark("HIGH_RAN", high_id, high_ran);
    for (;;)
        os_sleep_until(os_ticks() + 1000);
}

static void preempt_low(void *arg)
{
    (void)arg;
    if ((int32_t)(wake_tick - os_ticks()) <= 0)
        finish("RESULT FAIL high did not arm wake before low started");
    low_active = true;
    trace_mark("LOW_BEGIN", low_id, 0);
    uint32_t start = port_us();
    volatile uint32_t work = 1;
    while ((uint32_t)(port_us() - start) < 20000)
        work = work * 1664525u + 1013904223u;
    low_active = false;
    trace_mark("LOW_END", low_id, work);
    finish(high_ran ? NULL : "RESULT FAIL high did not preempt low");
}
#endif

#if SCENARIO_ipc
static int owner_id, waiter_id;
static os_mutex_t contested;
static volatile uint32_t shared;
static volatile bool attempting, acquired;

static bool fifo_test(void)
{
    os_queue_t queue;
    os_q_init(&queue, sizeof(uint32_t));
    uint32_t output = 99;
    if (os_recv(&queue, &output) || output != 99)
        return false;
    for (uint32_t i = 0; i < 8; ++i) {
        uint32_t source = i;
        if (!os_send(&queue, &source))
            return false;
        /* Volatile access makes source reuse observable even under LTO. */
        *(volatile uint32_t *)&source = 0xffffffffu;
    }
    uint32_t extra = 100;
    if (os_send(&queue, &extra))
        return false;
    for (uint32_t i = 0; i < 3; ++i) {
        if (!os_recv(&queue, &output) || output != i)
            return false;
    }
    for (uint32_t i = 8; i < 11; ++i) {
        if (!os_send(&queue, &i))
            return false;
    }
    for (uint32_t i = 3; i < 11; ++i) {
        if (!os_recv(&queue, &output) || output != i)
            return false;
    }
    return !os_recv(&queue, &output) && output == 10;
}

static void ipc_waiter(void *arg)
{
    (void)arg;
    trace_calibrate();
    os_sleep_until(os_ticks() + 5);
    if (os_unlock(&contested))
        finish("RESULT FAIL wrong-owner unlock accepted");
    attempting = true;
    trace_mark("WAITER_TRY", waiter_id, 0);
    os_lock(&contested);
    trace_mark("WAITER_IN", waiter_id, shared);
    if (shared != 2)
        finish("RESULT FAIL mutex admitted waiter before owner committed");
    shared = 3;
    acquired = true;
    if (!os_unlock(&contested))
        finish("RESULT FAIL waiter unlock");
    for (;;)
        os_sleep_until(os_ticks() + 1000);
}

static void ipc_owner(void *arg)
{
    (void)arg;
    os_lock(&contested);
    shared = 1;
    trace_mark("OWNER_IN", owner_id, shared);
    os_sleep_until(os_ticks() + 12);
    if (!attempting || acquired || shared != 1)
        finish("RESULT FAIL waiter did not block while owner held mutex");
    shared = 2;
    trace_mark("OWNER_EXIT", owner_id, shared);
    if (!os_unlock(&contested))
        finish("RESULT FAIL owner unlock");
    os_sleep_until(os_ticks() + 2);
    os_lock(&contested);
    bool ok = acquired && shared == 3;
    if (!os_unlock(&contested) || !ok)
        finish("RESULT FAIL mutex handoff");
    trace_mark("MUTEX_OK", owner_id, shared);
    if (!fifo_test())
        finish("RESULT FAIL FIFO copy/full/empty/wrap");
    trace_mark("FIFO_OK", owner_id, 11);
    finish(NULL);
}
#endif

void robot_main(void)
{
    os_init();
#if SCENARIO_preempt
    port_line("SCENARIO preempt");
    high_id = create(preempt_high, 3);
    low_id = create(preempt_low, 1);
#elif SCENARIO_ipc
    port_line("SCENARIO ipc");
    os_mutex_init(&contested);
    waiter_id = create(ipc_waiter, 3);
    owner_id = create(ipc_owner, 1);
#else
#if SCENARIO_load
    port_line("SCENARIO load");
    create(background_load, 4);
#elif SCENARIO_stress
    port_line("SCENARIO stress");
    create(background_load, 4);
#else
    port_line("SCENARIO demo");
#endif
    os_q_init(&sensor_queue, sizeof(packet_t));
    os_q_init(&motor_queue, sizeof(packet_t));
    os_mutex_init(&snapshot_lock);
    sensor_id = create(sensor, 3);
    controller_id = create(controller, 2);
    motor_id = create(motor, 1);
#endif
    os_start();
    finish("RESULT FAIL os_start returned");
}
