#!/usr/bin/env python3
"""Manage a guest-side echo loopback on /dev/ttyS1 (COM2).

Once running, anything the host writes to build/vm/com2.pty is written back
by the guest, so ptx's reader thread receives it and libvterm renders it. This
is what makes an end-to-end "type here, see it on the ptx screen" test
possible (tests/test_uart_echo).

Usage:
  scripts/vm/uart-echo.py start [--baud N] [--framing "cs8 -parenb"] [pty]
  scripts/vm/uart-echo.py stop
  scripts/vm/uart-echo.py status

The VM must be running (scripts/vm/run.sh --detach --no-console-log).
"""
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def load_helper():
    spec = importlib.util.spec_from_file_location(
        "uart_modem", os.path.join(HERE, "uart-framing.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("start", "stop", "status"):
        sys.exit(__doc__)
    action = sys.argv[1]
    argv = [a for a in sys.argv[2:] if not a.startswith("--")]
    baud = next((sys.argv[i + 1] for i, a in enumerate(sys.argv)
                 if a == "--baud" and i + 1 < len(sys.argv)), "9600")
    framing = next((sys.argv[i + 1] for i, a in enumerate(sys.argv)
                    if a == "--framing" and i + 1 < len(sys.argv)),
                   "cs8 -parenb -parodd -crtscts")

    uf = load_helper()
    if not os.path.exists(uf.CONSOLE):
        sys.exit(f"{uf.CONSOLE} missing; start the VM with "
                 "scripts/vm/run.sh --detach --no-console-log")

    log = os.path.join(uf.VM_DIR, "console.log")
    con = uf.Console(uf.CONSOLE, log_path=log if os.path.exists(log) else None)
    con.auto_detect()
    try:
        uf.login(con)
        if action == "status":
            out = con.run("pgrep -f TTYLOOP | head -1; echo S","S",6)
            pid = next((l.strip() for l in out.splitlines() if l.strip().isdigit()),
                       None)
            print(f"echo loop: {'running pid ' + pid if pid else 'not running'}")
        elif action == "stop":
            con.run("pkill -f TTYLOOP; echo S","S",6)
            print("echo loop stopped")
        else:
            # Framing first, then a detached read+echo loop over the UART.
            uf.guest_readback(con, [baud] + framing.split())
            loop = ("nohup sh -c 'while true; do "
                    "dd if=/dev/ttyS1 bs=128 count=1 2>/dev/null | "
                    "dd of=/dev/ttyS1 bs=128 2>/dev/null; "
                    "done # TTYLOOP' </dev/null >/dev/null 2>&1 & echo S")
            con.run(loop, "S", 6)
            print(f"echo loop started on /dev/ttyS1 ({baud} {framing})")
            print(f"host side: {uf.PORT}")
    finally:
        con.close()


if __name__ == "__main__":
    main()
