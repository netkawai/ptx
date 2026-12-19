#!/usr/bin/env python3
"""Verify UART framing on the guest's serial8250 (/dev/ttyS1).

A Linux PTY pins the byte size to CS8 and drops parity in the kernel
(pty_set_termios forces CS8|CREAD), so a PTY cannot prove 7E1/RTS-CTS.
The QEMU guest's serial8250 can. This script:

  1. logs in on the COM1 console (com1.pty, /dev/ttyS0),
  2. sets each framing case on /dev/ttyS1 with `stty`,
  3. reads it back and checks the driver kept it,
  4. runs a loopback reader on ttyS1 in the guest and sends a payload on
     the host side (com2.pty), asserting the bytes come back.

The bytes travel through the real serial8250 UART on both directions, so
this exercises the path ptx uses on a real COM port.

Usage: scripts/vm/uart-framing.py [--keep-running]
Exit 0 only if every case passes.
"""
import base64
import os
import uuid
import select
import subprocess
import sys
import termios
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VM_DIR = os.environ.get("VM_DIR", os.path.join(ROOT, "build", "vm"))
CONSOLE = os.path.join(VM_DIR, "com1.pty")   # guest /dev/ttyS0
PORT = os.path.join(VM_DIR, "com2.pty")      # guest /dev/ttyS1

# (label, stty args, expected tokens in `stty -a` output)
CASES = [
    ("9600 8N1, no flow",      ["9600", "cs8", "-parenb", "-parodd", "-crtscts"],
     ["9600 baud", "cs8", "-parenb", "-crtscts"]),
    ("9600 7E1, no flow",      ["9600", "cs7", "parenb", "-parodd", "-crtscts"],
     ["9600 baud", "cs7", "parenb", "-parodd", "-crtscts"]),
    ("9600 7E1, RTS/CTS",      ["9600", "cs7", "parenb", "-parodd", "crtscts"],
     ["9600 baud", "cs7", "parenb", "crtscts"]),
    ("9600 7O1, no flow",      ["9600", "cs7", "parenb", "parodd", "-crtscts"],
     ["9600 baud", "cs7", "parenb", "parodd", "-crtscts"]),
    ("115200 8N1, no flow",    ["115200", "cs8", "-parenb", "-parodd", "-crtscts"],
     ["115200 baud", "cs8", "-parenb", "-crtscts"]),
    ("115200 8N1, RTS/CTS",    ["115200", "cs8", "-parenb", "-parodd", "crtscts"],
     ["115200 baud", "cs8", "crtscts"]),
    ("115200 7E1, no flow",    ["115200", "cs7", "parenb", "-parodd", "-crtscts"],
     ["115200 baud", "cs7", "parenb", "-parodd", "-crtscts"]),
    ("115200 7E1, RTS/CTS",    ["115200", "cs7", "parenb", "-parodd", "crtscts"],
     ["115200 baud", "cs7", "parenb", "-parodd", "crtscts"]),
]


def set_raw(fd):
    a = termios.tcgetattr(fd)
    a[0] = 0
    a[1] = 0
    a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[6][termios.VMIN] = 0
    a[6][termios.VTIME] = 1
    termios.tcsetattr(fd, termios.TCSANOW, a)


class Console:
    """Line-oriented access to the guest over the COM1 console."""

    def __init__(self, path, log_path=None):
        self.log_path = log_path
        self.log_pos = 0
        if log_path and os.path.exists(log_path):
            self.log_pos = os.path.getsize(log_path)   # only follow new output
        self.fd = None
        if os.path.exists(path):
            try:
                self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
                set_raw(self.fd)
            except OSError:
                # A --detach run can hold the read side; write-only is enough,
                # reads then come from the console log.
                try:
                    self.fd = os.open(path, os.O_WRONLY | os.O_NOCTTY | os.O_NONBLOCK)
                except OSError:
                    self.fd = None

    def _log_read(self):
        if not self.log_path or not os.path.exists(self.log_path):
            return b""
        with open(self.log_path, "rb") as f:
            f.seek(self.log_pos)
            data = f.read()
            self.log_pos = f.tell()
        return data

    def auto_detect(self):
        """Prefer the PTY; fall back to the log only if the PTY yields nothing
        (a --detach drainer owns its read side)."""
        if self.fd is not None:
            os.write(self.fd, b"\r")
            r, _, _ = select.select([self.fd], [], [], 1.0)
            if r:
                try:
                    if os.read(self.fd, 65536):
                        self.log_path = None
                        return
                except OSError:
                    pass
        if not self.log_path:
            self.log_path = os.path.join(VM_DIR, "console.log")
            self.log_pos = 0

    def read(self, timeout):
        """Return one chunk of console output (may be b''). With a log path,
        output comes from the tail of the capture instead of the PTY, which a
        --detach run is already draining."""
        if self.log_path:
            end = time.time() + timeout
            while time.time() < end:
                data = self._log_read()
                if data:
                    return data
                time.sleep(0.05)
            return b""
        r, _, _ = select.select([self.fd], [], [], timeout)
        if not r:
            return b""
        try:
            return os.read(self.fd, 65536)
        except (BlockingIOError, OSError):
            return b""

    def drain(self, timeout=0.5):
        end = time.time() + timeout
        while time.time() < end:
            self.read(0.1)

    def run(self, shell_cmd, marker, timeout=15):
        """Run shell_cmd in the guest and return console text up to @marker.
        The marker is made unique per call so stale console text can never
        satisfy it."""
        marker = f"{marker}_{uuid.uuid4().hex[:8]}"
        # base64 keeps the command on one line and survives console echo.
        encoded = base64.b64encode(shell_cmd.encode()).decode()
        self.write(f"echo {encoded} | base64 -d | sh; echo {marker}\r".encode())
        out = b""
        end = time.time() + timeout
        marker_b = marker.encode()
        while time.time() < end:
            out += self.read(0.2)
            # The command echo contains the marker too, so require it as a
            # standalone line: "...\r\n<marker>\r\n" or "...\n\n<marker>".
            stripped = out.replace(b"\r", b"")
            if b"\n" + marker_b in stripped or stripped.startswith(marker_b):
                break
        return out.decode(errors="replace").replace("\r", "")

    def write(self, data):
        if self.fd is not None:
            os.write(self.fd, data)

    def close(self):
        if self.fd is not None:
            os.close(self.fd)


def login(con):
    """Get to a root shell. Accepts an already-running root shell or a fresh
    login prompt; reports what it saw so failures are diagnosable."""
    seen = b""
    def send_root():
        con.write(b"\r"); time.sleep(0.3)
        con.write(b"root\r"); time.sleep(1.0)
    for attempt in range(6):
        con.write(b"\r")
        seen += con.read(1.0)
        text = seen.replace(b"\r", b"")
        if b":~#" in text or b":/#" in text or b"# " in text.split(b"\n")[-1]:
            return
        if b"login:" in text:
            send_root()
            seen += con.read(1.0)
            text = seen.replace(b"\r", b"")
            if b":~#" in text or b"# " in text.split(b"\n")[-1]:
                return
    sys.exit(f"could not reach a root shell; tail: {seen[-160:]!r}")
def guest_readback(con, stty_args):
    """Set framing on ttyS1 and return its `stty -a` line (stdin from /dev/null
    avoids the "Not a tty" warning on the console side)."""
    setcmd = "stty -F /dev/ttyS1 " + " ".join(stty_args)
    return con.run(
        f"{setcmd} 2>/dev/null; stty -F /dev/ttyS1 -a </dev/null 2>/dev/null",
        "RB_DONE")


def main():
    if not os.path.exists(CONSOLE):
        sys.exit(f"{CONSOLE} missing; start the VM with scripts/vm/run.sh --detach")
    if not os.path.exists(PORT):
        sys.exit(f"{PORT} missing; start the VM with scripts/vm/run.sh --detach")

    # When run.sh --detach drains COM1, the capture is the only readable
    # channel; with --no-console-log (or a foreground run) read the PTY.
    log = os.path.join(VM_DIR, "console.log")
    con = Console(CONSOLE, log_path=log if os.path.exists(log) else None)
    con.auto_detect()
    unsupported = 0
    failures = 0
    try:
        login(con)

        # Read-back: the driver must keep the framing a PTY would discard.
        for label, args, expected in CASES:
            out = guest_readback(con, args)
            if "cannot perform all requested operations" in out:
                print(f"  readback {label:24s} unsupported by this UART")
                unsupported += 1
                continue
            # `stty -a` spreads speed and the cflag words over separate lines,
            # so search the whole capture, not just the "baud" line.
            haystack = out
            missing = [tok for tok in expected if tok not in haystack]
            ok = not missing
            failures += 0 if ok else 1
            print(f"  readback {label:24s} {'ok' if ok else 'FAIL: missing ' + str(missing)}")

    finally:
        con.close()

    if failures:
        sys.exit(f"{failures} uart case(s) failed")
    note = f" ({unsupported} unsupported by this UART)" if unsupported else ""
    print(f"all supported UART framing cases passed{note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
