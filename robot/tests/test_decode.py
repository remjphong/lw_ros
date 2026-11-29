"""Synthetic fixtures exercise the decoder without producing QEMU evidence."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from decode import COMMANDS, InvalidTrace, deadline_stats, decode


def fixture(scenario, rows):
    trace = "\n".join(",".join(map(str, row)) for row in rows)
    return ("SOURCE synthetic\n.text 100 0\n.data 4 536870912\n.bss 80 536870916\n"
            f"SCENARIO {scenario}\nTRACE BEGIN count={len(rows)} lost=0 observed_step_us=1 "
            f"overhead_total_us=2 overhead_n=1\nus,event,task,value\n{trace}\n"
            "TRACE END\nRESULT PASS\n")


def scheduler_fixture():
    rows = [(0, "READY", 0, 0), (0, "READY", 1, 0), (0, "RUN", 1, 0),
            (1, "CALIBRATION", -1, 0)]
    current = 1

    def switch(stamp, task, *, wake=True, requeue=False):
        nonlocal current
        if wake:
            rows.append((stamp, "READY", task, 0))
        rows.extend([(stamp + 1, "SWITCH_BEGIN", -1, 0),
                     (stamp + 2, "STACK_USED", current, 64)])
        if requeue:
            rows.append((stamp + 2, "READY", current, 0))
        if current == 0:
            rows.append((stamp + 3, "IDLE_OUT", 0, 0))
        if task == 0:
            rows.append((stamp + 3, "IDLE_IN", 0, 0))
        rows.extend([(stamp + 3, "RUN", task, 0), (stamp + 5, "SWITCH_END", -1, 0)])
        current = task

    return rows, switch


def synthetic_demo(scenario="demo"):
    rows, switch = scheduler_fixture()
    start = 10000
    rows.extend([(2, "ANCHOR_SPAN", 1, 2), (3, "WINDOW_START", 1, start),
                 (4, "WINDOW_END", 1, start + 220000)])
    switch(5, 0, wake=False)
    def background(stamp):
        switch(stamp, 4, requeue=True)
        switch(stamp + (6000 if scenario == "stress" else 2000), 0, wake=False)

    for seq, command in enumerate(COMMANDS):
        release = start + seq * 20000
        switch(release, 1, requeue=True)
        rows.extend([(release + 6, "RELEASE", 1, seq),
                     (release + 8, "STAGE_BEGIN", 1, seq),
                     (release + 9, "SAMPLE", 1, seq),
                     (release + 12, "STAGE_END", 1, seq)])
        switch(release + 13, 2)
        rows.extend([(release + 19, "STAGE_BEGIN", 2, seq),
                     (release + 25, "STAGE_END", 2, seq)])
        switch(release + 26, 3)
        rows.extend([(release + 32, "STAGE_BEGIN", 3, seq),
                     (release + 40, "APPLY", 3, seq),
                     (release + 40, "MOTOR_VALUE", 3, command & 0xffffffff),
                     (release + 40, "STAGE_END", 3, seq),
                     (release + 40, "DONE", 3, seq)])
        switch(release + 45, 0, wake=False)
        if scenario != "demo":
            background(release + 100)
            background(release + 10100)
    if scenario != "demo":
        background(start + 200100)
        background(start + 210100)
    switch(start + 221000, 1, requeue=True)
    rows.extend([(start + 221006, name, task, value)
                 for name, task, value in (("SAMPLES", 1, 10), ("APPLIED", 3, 10),
                                           ("DROPPED", 3, 0))])
    return fixture(scenario, rows)


def synthetic_preempt():
    rows, switch = scheduler_fixture()
    rows.extend([(2, "READY", 2, 0), (3, "HIGH_SLEEP", 1, 5)])
    switch(4, 2, wake=False)
    rows.append((10, "LOW_BEGIN", 2, 0))
    switch(5010, 1, requeue=True)
    rows.append((5016, "HIGH_RAN", 1, 1))
    switch(5017, 2, wake=False)
    rows.append((20010, "LOW_END", 2, 1))
    return fixture("preempt", rows)


def synthetic_ipc():
    rows, switch = scheduler_fixture()
    rows.append((2, "READY", 2, 0))
    switch(3, 2, wake=False)
    rows.append((9, "OWNER_IN", 2, 1))
    switch(10, 0, wake=False)
    switch(5000, 1, requeue=True)
    rows.append((5006, "WAITER_TRY", 1, 0))
    switch(5007, 0, wake=False)
    switch(12000, 2, requeue=True)
    rows.append((12006, "OWNER_EXIT", 2, 2))
    switch(12007, 1, requeue=True)
    rows.append((12013, "WAITER_IN", 1, 2))
    switch(12014, 2, wake=False)
    rows.extend([(12020, "MUTEX_OK", 2, 3), (12021, "FIFO_OK", 2, 11)])
    return fixture("ipc", rows)


class DecoderTests(unittest.TestCase):
    def test_pipeline_six_metrics(self):
        report = decode(synthetic_demo(), "demo", synthetic=True)
        self.assertEqual(report["source"], "synthetic")
        self.assertEqual(report["switch_us"], {"unit": "us", "n": 40, "min": 4,
                                                "median": 4.0, "max": 4})
        self.assertEqual(report["ready_to_run_us"]["n"], 40)
        self.assertEqual(report["execution_us"], {"unit": "us", "n": 10, "min": 18,
                                                   "median": 18.0, "max": 18})
        self.assertEqual(report["release_jitter_us"]["median"], 6)
        self.assertEqual(report["cpu"]["idle_us"], 220000 - 490)
        self.assertEqual(report["memory"]["flash"], 104)
        self.assertEqual(report["memory"]["static_ram"], 84)
        self.assertEqual(report["deadline_miss"]["n"], 10)
        self.assertEqual(report["deadline_miss"]["missed"], 0)

    def test_stage_must_be_running_in_record_order(self):
        text = synthetic_demo()
        for corrupt in (
            text.replace("STAGE_BEGIN,2,", "STAGE_BEGIN,99,")
                .replace("STAGE_END,2,", "STAGE_END,99,"),
            text.replace("10018,SWITCH_END,-1,0\n10019,STAGE_BEGIN,2,0",
                         "10018,STAGE_BEGIN,2,0\n10018,SWITCH_END,-1,0"),
        ):
            with self.assertRaisesRegex(InvalidTrace, "was not running"):
                decode(corrupt, "demo", synthetic=True)
        decode(text.replace("10019,STAGE_BEGIN", "10018,STAGE_BEGIN"), "demo", synthetic=True)

    def test_background_budget_from_actual_dispatch(self):
        for scenario, budget in (("load", 2000), ("stress", 6000)):
            text = synthetic_demo(scenario)
            report = decode(text, scenario, synthetic=True)
            self.assertEqual(report["background"]["cpu_us"]["median"], budget - 4)
            for other in ({"demo", "load", "stress"} - {scenario}):
                with self.assertRaises(InvalidTrace):
                    decode(text.replace(f"SCENARIO {scenario}", f"SCENARIO {other}"),
                           other, synthetic=True)
            with self.assertRaisesRegex(InvalidTrace, "separately dispatched"):
                decode(synthetic_demo().replace("SCENARIO demo", f"SCENARIO {scenario}"),
                       scenario, synthetic=True)

    def test_preempt_and_ipc(self):
        for scenario, text in (("preempt", synthetic_preempt()), ("ipc", synthetic_ipc())):
            with self.subTest(scenario=scenario):
                self.assertGreater(decode(text, scenario, synthetic=True)["switch_us"]["n"], 0)

    def test_deadline_includes_incomplete_but_excludes_future_deadline(self):
        self.assertEqual(deadline_stats({0: 0, 1: 1, 2: 11, 3: 15},
                                       {0: 20000, 2: 20012}, 20011),
                         {"missed": 2, "n": 3, "unit": "%", "value": 200 / 3})

    def test_corruption_is_rejected(self):
        original = synthetic_demo()
        for old, new in (
            ("RESULT PASS", "RESULT FAIL CPU fault\nRESULT PASS"),
            ("TRACE END", ""), ("lost=0", "lost=1"),
            ("SCENARIO demo", "SCENARIO ipc"), (",SAMPLE,1,1\n", ",SAMPLE,1,3\n"),
            (",APPLY,3,0\n", ",WRONG,3,0\n"), (",MOTOR_VALUE,3,7\n", ",MOTOR_VALUE,3,8\n"),
            ("10001,SWITCH_BEGIN", "10001,OTHER"), ("10005,SWITCH_END", "10005,OTHER"),
            ("10008,STAGE_BEGIN", "1,STAGE_BEGIN"), ("10009,SAMPLE,1,0\n", ""),
            (",STACK_USED,1,64", ",STACK_FAULT,1,0"), ("us,event,task,value", "bad_header"),
        ):
            with self.subTest(old=old), self.assertRaises(InvalidTrace):
                decode(original.replace(old, new), "demo", synthetic=True)

    def test_provenance_and_assertions(self):
        with self.assertRaises(InvalidTrace):
            decode(synthetic_demo(), "demo", sha="a" * 40)
        with self.assertRaises(InvalidTrace):
            decode(synthetic_preempt().replace("HIGH_RAN,1,1", "HIGH_RAN,1,0"),
                   "preempt", synthetic=True)
        with self.assertRaises(InvalidTrace):
            decode(synthetic_ipc().replace("WAITER_IN,1,2", "WAITER_IN,1,1"),
                   "ipc", synthetic=True)

    def test_timestamp_wrap(self):
        offset = (1 << 32) - 5020
        lines = []
        for line in synthetic_preempt().splitlines():
            if line[0].isdigit() and "," in line:
                stamp, rest = line.split(",", 1)
                line = f"{(int(stamp) + offset) & 0xffffffff},{rest}"
            lines.append(line)
        wrapped = decode("\n".join(lines), "preempt", synthetic=True)
        self.assertEqual(wrapped["cpu"]["window_us"], 20000)


if __name__ == "__main__":
    unittest.main()
