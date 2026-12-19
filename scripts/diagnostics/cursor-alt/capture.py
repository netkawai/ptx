#!/usr/bin/env python3
"""Captures a real full-screen TUI's byte stream through a PTY proxy.

Runs `opencode` (or a program given on the command line) inside a PTY,
records everything it writes to the terminal until it quits, and saves the
raw bytes for opencode_probe.c to replay through libvterm.

Usage: python3 scripts/diagnostics/cursor-alt/capture.py [program] OUTPUT
"""
import fcntl
import os
import pty
import select
import signal
import struct
import sys
import termios
import time


def capture(program, out_path, rows=24, cols=80, timeout=20.0, quit_after=8.0):
    pid, fd = pty.fork()
    if pid == 0:
        os.environ["TERM"] = "xterm-256color"
        os.execlp(program, program)

    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
    os.set_blocking(fd, False)

    out = bytearray()
    start = time.time()
    sent_quit = False
    while time.time() - start < timeout:
        r, _, _ = select.select([fd], [], [], 0.2)
        if r:
            try:
                chunk = os.read(fd, 65536)
            except OSError:
                break
            if not chunk:
                break
            out += chunk
        if not sent_quit and time.time() - start > quit_after:
            try:
                os.write(fd, b"\x03")       # Ctrl-C: opencode exits cleanly
            except OSError:
                break
            sent_quit = True

    try:
        while True:
            chunk = os.read(fd, 65536)
            if not chunk:
                break
            out += chunk
    except OSError:
        pass
    try:
        os.kill(pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    os.waitpid(pid, 0)

    with open(out_path, "wb") as fh:
        fh.write(out)
    print(f"wrote {out_path} ({len(out)} bytes)")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(2)
    capture(sys.argv[1], sys.argv[2])
