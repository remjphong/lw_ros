"""Run the guest until it emits a complete UART result line."""

import os
import re
import selectors
import subprocess
import sys
import time


RESULT = re.compile(rb"RESULT (PASS|FAIL)(?:[ \t]+[^\r\n]*)?")


def main():
    deadline = time.monotonic() + float(sys.argv[1])
    status = None
    timed_out = False
    pending = b""
    with subprocess.Popen(sys.argv[2:], stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE) as guest:
        stopping = False
        eof = False
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(guest.stdout, selectors.EVENT_READ)
                while not eof or guest.poll() is None:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        if stopping:
                            print("QEMU did not terminate cleanly", file=sys.stderr)
                            return 1
                        timed_out = status is None
                        if guest.poll() is None:
                            guest.terminate()
                        stopping = True
                        deadline = time.monotonic() + 2
                        continue
                    if eof:
                        try:
                            guest.wait(timeout=remaining)
                        except subprocess.TimeoutExpired:
                            pass
                        continue
                    if not selector.select(remaining):
                        continue
                    chunk = os.read(guest.stdout.fileno(), 8192)
                    if not chunk:
                        eof = True
                        continue
                    sys.stdout.buffer.write(chunk)
                    sys.stdout.buffer.flush()
                    *lines, pending = (pending + chunk).split(b"\n")
                    for line in lines:
                        match = RESULT.fullmatch(line.rstrip(b"\r"))
                        if match:
                            if status is None:
                                status = match.group(1)
                                if not stopping:
                                    deadline = time.monotonic() + 0.05
                            else:
                                status = b"FAIL"
            code = guest.wait()
        finally:
            if guest.poll() is None:
                guest.kill()
                guest.wait()

    if timed_out:
        print("QEMU timed out before a UART result", file=sys.stderr)
        return 124
    if code:
        print(f"QEMU exit status {code}", file=sys.stderr)
        return 1
    if status != b"PASS":
        print("Expected UART marker RESULT PASS", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(str(error))
