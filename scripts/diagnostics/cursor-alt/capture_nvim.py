#!/usr/bin/env python3
"""Captures nvim's byte stream through a PTY, runs a few commands that scroll
the screen, then quits with :q!. Output is replayed by the probes."""
import fcntl, os, pty, select, signal, struct, sys, termios, time

out_path = sys.argv[1] if len(sys.argv) > 1 else "build/nvim-raw.bin"
pid, fd = pty.fork()
if pid == 0:
    os.environ["TERM"] = "xterm-256color"
    os.execvp("nvim", ["nvim", "-u", "NONE", "-i", "NONE", "-n"])
fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 0, 0))
os.set_blocking(fd, False)
out = bytearray()
def drain(secs):
    end = time.time() + secs
    while time.time() < end:
        r,_,_ = select.select([fd], [], [], 0.1)
        if r:
            try:
                d = os.read(fd, 65536)
            except OSError:
                return
            if not d: return
            out.extend(d)
os.write(fd, b":set number\r")   # enter command mode then command
drain(0.5)
for i in range(60):
    os.write(fd, b"iemit line %d\r" % i)
    drain(0.02)
os.write(fd, b"\x1b")   # normal mode
drain(0.3)
os.write(fd, b":q!\r")
drain(1.0)
try: os.kill(pid, signal.SIGTERM)
except ProcessLookupError: pass
os.waitpid(pid, 0)
open(out_path, "wb").write(out)
print(f"wrote {out_path} ({len(out)} bytes)")
