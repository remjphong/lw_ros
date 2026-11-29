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
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(guest.stdout, selectors.EVENT_READ)
                while status is None:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0 or not selector.select(remaining):
                        timed_out = True
                        break
                    chunk = os.read(guest.stdout.fileno(), 8192)
                    if not chunk:
                        break
                    sys.stdout.buffer.write(chunk)
                    sys.stdout.buffer.flush()
                    *lines, pending = (pending + chunk).split(b"\n")
                    for line in lines:
                        match = RESULT.fullmatch(line.rstrip(b"\r"))
                        if match:
                            if status is not None:
                                status = b"FAIL"
                                break
                            status = match.group(1)
        finally:
            if status is not None and guest.poll() is None:
                # Let a guest that exits immediately after printing report
                # its natural status before terminating a parked firmware.
                try:
                    guest.wait(timeout=0.05)
                except subprocess.TimeoutExpired:
                    pass
            if guest.poll() is None:
                guest.terminate()
            try:
                code = guest.wait(timeout=2)
            except subprocess.TimeoutExpired:
                guest.kill()
                guest.wait()
                print("QEMU did not terminate cleanly", file=sys.stderr)
                return 1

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
