import pathlib
import subprocess
import sys
import unittest


class RunnerTest(unittest.TestCase):
    def test_fail_after_pass_in_separate_write(self):
        runner = pathlib.Path(__file__).resolve().parents[1] / "run.py"
        guest = (
            "import os, time\n"
            "os.write(1, b'RESULT PASS\\n')\n"
            "time.sleep(0.015)\n"
            "os.write(1, b'RESULT FAIL late error\\n')\n"
        )
        result = subprocess.run(
            [sys.executable, str(runner), "2", sys.executable, "-c", guest],
            capture_output=True, timeout=5,
        )
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout.splitlines(),
                         [b"RESULT PASS", b"RESULT FAIL late error"])


if __name__ == "__main__":
    unittest.main()
