"""Stream guest UART until a complete terminal result or a bounded timeout."""
import os
import selectors
import subprocess
import sys
import time

def run(elf):
    command = ["qemu-system-arm", "-M", "lm3s6965evb", "-nographic",
               "-monitor", "none", "-serial", "stdio", "-kernel", elf]
    deadline = time.monotonic() + int(os.getenv("QEMU_TIMEOUT", "60"))
    proc = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    pending = b""
    try:
        with selectors.DefaultSelector() as poll:
            poll.register(proc.stdout, selectors.EVENT_READ)
            while time.monotonic() < deadline:
                if not poll.select(max(0, deadline - time.monotonic())):
                    break
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    print("QEMU exited before result", file=sys.stderr)
                    return 1
                pending += chunk
                while b"\n" in pending:
                    line, pending = pending.split(b"\n", 1)
                    print(line.decode(errors="replace").rstrip(), flush=True)
                    words = line.split()
                    if words[:2] == [b"RESULT", b"FAIL"]:
                        return 1
                    if words[:2] == [b"RESULT", b"PASS"]:
                        return 0
        print("QEMU timeout", file=sys.stderr)
        return 124
    finally:
        proc.kill()
        proc.wait()

if __name__ == "__main__":
    sys.exit(run(sys.argv[1]))
