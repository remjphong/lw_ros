#!/usr/bin/env python3
"""Validate one RobotOS trace and emit a JSON measurement with provenance."""
import argparse
import json
import re
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
from statistics import median

SCENARIOS = ("demo", "preempt", "ipc", "load", "stress")
PIPELINE = ("demo", "load", "stress")
COMMANDS = (-80, 7, 43, 80, -20, 19, 80, -80, 80, 4)
MASK = (1 << 32) - 1
PERIOD_US = 20_000
WINDOW_US = 220_000
HEADER = "us,event,task,value"
META = re.compile(
    r"TRACE BEGIN count=(\d+) lost=(\d+) observed_step_us=(\d+) "
    r"overhead_total_us=(\d+) overhead_n=(\d+)"
)
ROW = re.compile(r"(\d+),([A-Z_]+),(-?\d+),(\d+)")


class InvalidTrace(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise InvalidTrace(message)


@dataclass(frozen=True)
class Event:
    us: int
    name: str
    task: int
    value: int
    order: int


def signed32(value):
    return ((value + (1 << 31)) & MASK) - (1 << 31)


def distribution(samples, unit):
    samples = list(samples)
    return {
        "unit": unit, "n": len(samples),
        "min": min(samples) if samples else None,
        "median": median(samples) if samples else None,
        "max": max(samples) if samples else None,
    }


def parse(text, scenario, synthetic):
    lines = [line.strip() for line in text.splitlines()]
    require(("SOURCE synthetic" in lines) == synthetic, "source label mismatch")
    results = [line for line in lines if line.startswith("RESULT ")]
    require(results == ["RESULT PASS"], f"expected one RESULT PASS, got {results}")
    require("STACK_FAULT" not in text, "kernel reported a stack fault")
    require([line for line in lines if line.startswith("SCENARIO ")] ==
            [f"SCENARIO {scenario}"], "missing or wrong scenario marker")
    starts = [i for i, line in enumerate(lines) if line.startswith("TRACE BEGIN")]
    require(len(starts) == 1 and lines.count("TRACE END") == 1 and
            lines.count(HEADER) == 1, "missing or duplicate trace markers")
    start = starts[0]
    end = lines.index("TRACE END")
    require(lines.index(f"SCENARIO {scenario}") < start < end <
            lines.index("RESULT PASS"), "marker order")
    match = META.fullmatch(lines[start])
    require(match and lines[start + 1] == HEADER, "invalid trace metadata or CSV header")
    count, lost, step, overhead, trials = map(int, match.groups())
    require(lost == 0, f"trace overflow: {lost}")
    require(0 < count == end - start - 2 and 0 < trials <= count, "trace count/metadata mismatch")
    require(sum(ROW.fullmatch(line) is not None for line in lines) == count,
            "trace rows outside frame")
    events = []
    raw_previous = elapsed = 0
    for order, line in enumerate(lines[start + 2:end]):
        match = ROW.fullmatch(line)
        require(match, f"bad trace row: {line!r}")
        raw, name, task, value = match.groups()
        raw, task, value = int(raw), int(task), int(value)
        require(raw <= MASK and value <= MASK and task >= -1, "invalid trace field")
        if order == 0:
            elapsed = raw
        else:
            delta = signed32(raw - raw_previous)
            require(delta >= 0, f"timestamp moved backwards at row {order + 1}")
            elapsed += delta
        raw_previous = raw
        events.append(Event(elapsed, name, task, value, order))
    require(step > 0, "no positive timer step observed")
    require([event.value for event in events if event.name == "CALIBRATION"] ==
            list(range(trials)), "calibration trace incomplete")
    return events, {"records": count, "lost": lost, "observed_step_us": step,
                    "overhead_total_us": overhead, "overhead_n": trials,
                    "overhead_mean_us": overhead / trials}


def only(by_name, name):
    rows = by_name[name]
    require(len(rows) == 1, f"expected one {name}; got {len(rows)}")
    return rows[0]


def overlap(start, end, low, high):
    return max(0, min(end, high) - max(start, low))


def scheduler(events):
    """Rebuild task slices from RUN and the boundaries of the PendSV interval."""
    ready, stack, slices = {}, {}, defaultdict(list)
    switches, latency = [], []
    idle = []
    idle_start = switch_start = current = run_start = incoming = None
    for row in events:
        stamp, name, task = row.us, row.name, row.task
        if name == "READY":
            require(task >= 0 and task not in ready, f"duplicate/invalid READY for {task}")
            ready[task] = stamp
        elif name == "RUN":
            require(task in ready, f"RUN without READY for {task}")
            latency.append((stamp, stamp - ready.pop(task)))
            if switch_start is None:
                require(current is None, "RUN without switch boundary")
                current, run_start = task, stamp
            else:
                require(incoming is None, "two RUN records in one switch")
                incoming = task
        elif name == "SWITCH_BEGIN":
            require(switch_start is None and current is not None and task == -1,
                    "invalid or nested SWITCH_BEGIN")
            switch_start = stamp
            slices[current].append((run_start, stamp))
        elif name == "SWITCH_END":
            require(switch_start is not None and task == -1, "unpaired SWITCH_END")
            switches.append((switch_start, stamp))
            if incoming is not None:
                current = incoming
            run_start = stamp
            switch_start = incoming = None
        elif name in ("STAGE_BEGIN", "STAGE_END"):
            require(switch_start is None and current == task,
                    f"{name} from task {task} while it was not running at row {row.order}")
        elif name == "IDLE_IN":
            require(idle_start is None, "duplicate IDLE_IN")
            idle_start = (stamp, task)
        elif name == "IDLE_OUT":
            require(idle_start is not None and task == idle_start[1], "unpaired IDLE_OUT")
            idle.append((idle_start[0], stamp))
            idle_start = None
        elif name == "STACK_USED":
            require(task >= 0 and row.value > 0, "invalid stack sample")
            stack[task] = max(row.value, stack.get(task, 0))
    require(switch_start is None and switches and latency and stack,
            "incomplete scheduler/stack trace")
    for task in {event.task for event in events if event.name == "RUN"} - {current}:
        require(task in stack, f"missing stack sample for scheduled task {task}")
    # Final running/idle intervals are bounded by the final observed event.
    slices[current].append((run_start, events[-1].us))
    if idle_start:
        idle.append((idle_start[0], events[-1].us))
    return slices, switches, latency, idle, stack


def preempt(by_name):
    sleep, begin, ran, end = (only(by_name, name) for name in
                              ("HIGH_SLEEP", "LOW_BEGIN", "HIGH_RAN", "LOW_END"))
    require(sleep.task == ran.task and begin.task == end.task and ran.task != begin.task
            and ran.value == 1 and sleep.order < begin.order < ran.order < end.order,
            "high did not execute inside the low busy window")
    ready = [row for row in by_name["READY"]
             if row.task == ran.task and begin.order < row.order < ran.order]
    dispatch = [row for row in by_name["RUN"]
                if row.task == ran.task and begin.order < row.order < ran.order]
    resumed = any(row.task == begin.task and ran.order < row.order < end.order
                  for row in by_name["RUN"])
    require(len(ready) == len(dispatch) == 1 and ready[0].order < dispatch[0].order
            and resumed, "missing high wake/dispatch or low resume")
    return begin.us, end.us


def ipc(by_name):
    owner, attempt, release, enter, mutex, fifo = (only(by_name, name) for name in
        ("OWNER_IN", "WAITER_TRY", "OWNER_EXIT", "WAITER_IN", "MUTEX_OK", "FIFO_OK"))
    require(owner.order < attempt.order < release.order < enter.order <
            mutex.order < fifo.order and owner.task == release.task == mutex.task ==
            fifo.task and attempt.task == enter.task != owner.task and
            (owner.value, release.value, enter.value, mutex.value, fifo.value) ==
            (1, 2, 2, 3, 11), "missing FIFO or mutex contention evidence")
    require(any(row.task == owner.task and attempt.order < row.order < release.order
                for row in by_name["RUN"]), "owner did not resume while waiter blocked")
    return owner.us, fifo.us


def deadline_stats(releases, dones, end):
    eligible = {seq: start for seq, start in releases.items() if start + PERIOD_US <= end}
    missed = sum(dones.get(seq, end + 1) > start + PERIOD_US
                 for seq, start in eligible.items())
    return {"missed": missed, "n": len(eligible), "unit": "%",
            "value": 100 * missed / len(eligible) if eligible else None}


def pipeline(by_name, slices):
    start, end = (only(by_name, name) for name in ("WINDOW_START", "WINDOW_END"))
    require(start.order < end.order and start.task == end.task, "invalid window markers")
    low = start.us + signed32(start.value - start.us)
    high = low + WINDOW_US
    require((high & MASK) == end.value and end.us <= low, "invalid pipeline window")
    sample, applied, dropped = (only(by_name, name) for name in
                               ("SAMPLES", "APPLIED", "DROPPED"))
    require(sample.task == start.task and applied.task == dropped.task and
            sample.value == applied.value == len(COMMANDS) and dropped.value == 0 and
            high <= sample.us <= applied.us <= dropped.us, "pipeline counters disagree")
    names = ("RELEASE", "SAMPLE", "APPLY", "DONE", "MOTOR_VALUE")
    for name in names:
        rows = by_name[name]
        require(len(rows) == len(COMMANDS), f"incomplete pipeline: {name}")
        expected = [value & MASK for value in COMMANDS] if name == "MOTOR_VALUE" else list(
            range(len(COMMANDS)))
        require([row.value for row in rows] == expected, f"wrong {name} sequence/value")

    starts = defaultdict(list)
    ends = defaultdict(list)
    for row in by_name["STAGE_BEGIN"]:
        starts[row.value].append(row)
    for row in by_name["STAGE_END"]:
        ends[row.value].append(row)
    require(set(starts) == set(ends) == set(range(len(COMMANDS))), "missing/extra stage sequence")
    execution, release_jitter = [], []
    for seq, (release, sensed, apply, done, value) in enumerate(zip(
            *(by_name[name] for name in names))):
        before, after = starts[seq], ends[seq]
        require(release.task == sensed.task == start.task and apply.task == done.task ==
                value.task == applied.task != start.task and len(before) == len(after) == 3 and
                [row.task for row in before] == [row.task for row in after] and
                len({row.task for row in before}) == 3 and
                before[0].task == release.task and before[2].task == done.task and
                release.order < before[0].order < sensed.order < after[0].order <
                before[1].order < after[1].order < before[2].order < apply.order <
                value.order < after[2].order < done.order < sample.order,
                f"invalid pipeline stage order for seq {seq}")
        execution.append(sum(overlap(begin.us, finish.us, a, b)
                             for begin, finish in zip(before, after)
                             for a, b in slices[begin.task]))
        release_jitter.append(release.us - (low + seq * PERIOD_US))

    releases = {row.value: row.us for row in by_name["RELEASE"]}
    dones = {row.value: row.us for row in by_name["DONE"]}
    span = only(by_name, "ANCHOR_SPAN")
    require(span.task == start.task and span.order < start.order and span.value < 1000,
            "invalid tick/timebase anchor")
    return low, high, {
        "execution_us": distribution(execution, "us"),
        "execution_span_us": max(execution) - min(execution),
        "release_jitter_us": distribution(release_jitter, "us"),
        "deadline_miss": deadline_stats(releases, dones, high),
        "pipeline": {"samples": sample.value, "applied": applied.value,
                     "dropped": dropped.value, "anchor_span_us": span.value},
    }


def background_workload(by_name, slices, scenario, low, high):
    pipeline_tasks = {row.task for row in by_name["STAGE_BEGIN"]}
    idle_tasks = {row.task for row in by_name["IDLE_IN"]}
    runs = by_name["RUN"]
    other = {row.task for row in runs} - pipeline_tasks - idle_tasks
    if scenario == "demo":
        require(not other, "unexpected background dispatch in demo")
        return {}
    require(len(other) == 1, "expected one separately dispatched background task")
    task, = other
    dispatch = [row.us for row in runs if row.task == task]
    require(len(dispatch) >= 2, "missing periodic background dispatch")
    period = 10_000
    budget = 2_000 if scenario == "load" else 6_000
    # Compare completed dispatch-to-dispatch periods inside the measurement window.
    # The guest releases on 1 ms ticks; allow one tick for dispatch phase and cost.
    cycles = [(a, b) for a, b in zip(dispatch, dispatch[1:]) if low <= a < b <= high]
    require(len(cycles) >= (high - low) // period - 1, "insufficient background periods")
    durations, cpu = [], []
    for a, b in cycles:
        durations.append(b - a)
        cpu.append(sum(overlap(start, end, a, b) for start, end in slices[task]))
    require(all(abs(duration - period) <= 1000 for duration in durations),
            "background dispatch period differs from 10 ticks")
    require(all(abs(used - budget) <= 1000 for used in cpu),
            "background CPU time inconsistent with scenario budget")
    return {"background": {"task": task, "period_us": distribution(durations, "us"),
                           "cpu_us": distribution(cpu, "us"), "budget_us": budget}}


def memory(text, stack):
    sections = {}
    for line in text.splitlines():
        match = re.fullmatch(r"\s*(\.\S+)\s+(\d+)\s+\d+\s*", line)
        if match:
            name, value = match.groups()
            require(name not in sections, f"duplicate ELF size for {name}")
            sections[name] = int(value)
    require(sections.get(".text", 0) > 0 and sections.get(".bss", 0) > 0,
            "missing ELF size -A output")
    return {"unit": "bytes", "elf_n": 1, "flash": sum(sections.get(section, 0)
             for section in (".text", ".rodata", ".data")),
            "static_ram": sections.get(".data", 0) + sections[".bss"],
            "stack_task_n": len(stack), "stack_high_water": stack}


def decode(text, scenario, *, synthetic=False, sha=None):
    if not synthetic:
        require(sha and re.fullmatch(r"[0-9a-f]{40}", sha), "full QEMU git SHA required")
        lines = text.splitlines()
        require(lines.count(f"SOURCE qemu SHA={sha}") == 1,
                "missing or mismatched QEMU SHA marker")
        require(lines.count("BOOT RobotOS Cortex-M3") == 1,
                "missing or duplicate Cortex-M3 boot marker")
    events, metadata = parse(text, scenario, synthetic)
    by_name = defaultdict(list)
    for row in events:
        by_name[row.name].append(row)
    slices, switches, latency, idle, stack = scheduler(events)
    extra = {}
    if scenario in PIPELINE:
        low, high, extra = pipeline(by_name, slices)
        extra.update(background_workload(by_name, slices, scenario, low, high))
        require(idle, "no idle intervals recorded for pipeline")
    else:
        low, high = (preempt if scenario == "preempt" else ipc)(by_name)
    window = high - low
    require(window > 0 and high <= events[-1].us, "measurement window incomplete")
    idle_us = sum(overlap(a, b, low, high) for a, b in idle)
    # The switch ending at IDLE_IN/starting at IDLE_OUT is kernel work.
    idle_us -= sum(overlap(max(a, c), min(b, d), low, high)
                   for a, b in idle for c, d in switches if max(a, c) < min(b, d))
    require(0 <= idle_us <= window, "impossible idle duration")
    switch_stats = distribution((b - a for a, b in switches if low <= a <= b <= high), "us")
    latency_stats = distribution((delay for stamp, delay in latency
                                  if low <= stamp - delay <= stamp < high), "us")
    require(switch_stats["n"] and latency_stats["n"], "no in-window switch/dispatch samples")
    return {
        "source": "synthetic" if synthetic else "qemu", "sha": sha, "scenario": scenario,
        "trace": metadata, "switch_us": switch_stats, "ready_to_run_us": latency_stats,
        "cpu": {"unit": "%", "n": 1, "value": 100 * (window - idle_us) / window,
                "window_us": window, "idle_us": idle_us},
        "memory": memory(text, stack), **extra,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--scenario", choices=SCENARIOS, required=True)
    parser.add_argument("--synthetic", action="store_true")
    parser.add_argument("--sha")
    args = parser.parse_args()
    try:
        if args.synthetic and args.sha:
            raise InvalidTrace("synthetic logs cannot carry a QEMU SHA")
        result = decode(args.log.read_text(encoding="utf-8"), args.scenario,
                        synthetic=args.synthetic, sha=args.sha)
    except (OSError, UnicodeError, InvalidTrace) as error:
        parser.exit(1, f"invalid trace: {error}\n")
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
