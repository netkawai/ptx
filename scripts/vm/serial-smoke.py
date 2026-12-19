#!/usr/bin/env python3
"""Smoke test: talk to the guest COM2 (/dev/ttyS1) through the host PTY.

Usage: scripts/vm/serial-smoke.py [build/vm/com2.pty]

The guest kernel console is mirrored on ttyS1 (console=ttyS0 but the virt
init redirects the prompt to ttyS1), so the script logs in and echoes a
marker. Exit 0 on success.
"""
import os
import select
import sys
import termios
import time

PTY = sys.argv[1] if len(sys.argv) > 1 else "build/vm/com2.pty"
MARKER = "host-to-guest-ok"


def set_raw(fd):
    a = termios.tcgetattr(fd)
    a[0] = 0                  # iflag
    a[1] = 0                  # oflag
    a[3] = 0                  # lflag
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[6][termios.VMIN] = 0
    a[6][termios.VTIME] = 1
    termios.tcsetattr(fd, termios.TCSANOW, a)


def read_until(fd, needle, timeout):
    out = b""
    end = time.time() + timeout
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.2)
        if not r:
            continue
        try:
            chunk = os.read(fd, 65536)
        except BlockingIOError:
            continue
        except OSError as e:
            sys.exit(f"read failed: {e}")
        out += chunk
        if needle is not None and needle in out:
            break
    return out


def main():
    if not os.path.exists(PTY):
        sys.exit(f"{PTY} missing; start the VM with scripts/vm/run.sh --detach")
    fd = os.open(PTY, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        set_raw(fd)
        read_until(fd, b"login:", 20) or read_until(fd, b"#", 1)
        os.write(fd, b"\r")
        read_until(fd, b"#", 10) or read_until(fd, b"login:", 1)
        os.write(fd, b"root\r")
        read_until(fd, b"#", 10)
        os.write(fd, f"echo {MARKER}\r".encode())
        out = read_until(fd, f"{MARKER}\r\n".encode(), 10)
        if MARKER.encode() in out.replace(b"\r", b""):
            print(f"OK: host -> guest over {PTY}")
            return 0
        sys.exit(f"FAIL: marker not seen; last output: {out[-200:]!r}")
    finally:
        os.close(fd)


if __name__ == "__main__":
    sys.exit(main())
