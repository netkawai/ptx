# QEMU serial-port test VM

A throwaway virtual machine with two 16550A UARTs (COM1/COM2) wired to host
PTYs, so ptx (or any serial client) can be developed and tested against a
"real" serial port without hardware.

Everything the scripts create lives under `build/vm/` (git-ignored).

## Layout

| Host path | Guest path | Purpose |
| --- | --- | --- |
| `build/vm/com1.pty` | `/dev/ttyS0` (COM1) | VM console (only in `--detach` mode) |
| `build/vm/com2.pty` | `/dev/ttyS1` (COM2) | the port under test |

`com1.pty` / `com2.pty` are **symlinks that QEMU creates** to the
`/dev/pts/N` it allocated (`-chardev pty,path=...`). They disappear when QEMU
exits. In foreground mode the console is on the terminal's stdio instead, and
only `com2.pty` is created.

## Scripts

```sh
scripts/vm/setup.sh            # download ISOs (cached under build/vm/), create disk
scripts/vm/run.sh              # boot the VM interactively (console on this terminal)
scripts/vm/run.sh --detach     # boot headless, console -> build/vm/console.log
scripts/vm/run.sh --stop       # stop a --detach instance
scripts/vm/serial-smoke.py     # log in over com2.pty and echo a marker (assert)
scripts/vm/bridge.sh           # optional socat PTP bridge for com2
```

ISOs are pinned to Alpine **3.25.1** (`ALPINE_VERSION=...` to override) from
`latest-stable`. If `xorriso` is available, `setup.sh` extracts
`/boot/vmlinuz-virt` and `/boot/initramfs-virt` into `build/vm/boot/`, and
`run.sh` boots them with `-kernel`/`-initrd`; the guest is at a login prompt
in a few seconds.

## Verified behaviour of the ISO boot

The console is pinned to **`/dev/ttyS0`** (COM1). The kernel line carries
`noautodetect_serial`, which stops Alpine's init from spawning a getty on
every serial port it detects — without it, a login shell lands on `ttyS1`
(COM2), the very port under test. With that flag, `ttyS1` is free.

Confirmed in the guest: `serial8250` honours framing that a PTY refuses.
`stty -F /dev/ttyS1 115200 cs7 parenb -parodd -crtscts` sticks and reads back
as `cs7 parenb -parodd -crtscts`, so **7E1 is genuinely testable here**, and
`ttyS1` also accepts `crtscts` and 2 Mbps.

Basic smoke test:

```sh
scripts/vm/run.sh --detach
sleep 15
python3 scripts/vm/serial-smoke.py       # -> OK: host -> guest over build/vm/com2.pty
```

The smoke test opens `build/vm/com2.pty` raw (like a real COM port), logs in
as `root` (no password) and asserts that a command typed on the host is seen
in the guest. `minicom -D build/vm/com2.pty -8` gives the same thing
interactively; quit with `Ctrl-A X`.

An installed disk (`build/vm/alpine.qcow2`, `run.sh --install` once) is only
needed to persist guest state.

### Framing verification (7E1, RTS/CTS)

A PTY pins the byte size to 8 and drops parity **in the kernel**
(`pty_set_termios` forces `CS8|CREAD`), so a PTY cannot prove 7E1. The guest
UART can. `scripts/vm/uart-framing.py` logs in on COM1, sets each framing on
`/dev/ttyS1`, and asserts `stty` read it back unchanged:

```sh
scripts/vm/run.sh --detach --no-console-log
sleep 15
python3 scripts/vm/uart-framing.py
scripts/vm/run.sh --stop
```

Cases: 9600/115200 × 8N1/7E1/7O1 × RTS/CTS on/off. All pass; the read-back
tracks the request (7E1 → `cs7 parenb`, 8N1 → `cs8 -parenb`), so it is a real
assertion.

**2 Mbps is not supported by this guest.** The emulated `8250` rejects it
(`stty ... 2000000` → "cannot perform all requested operations"), so the
script sticks to 9600 and 115200. Byte-path integrity (writes, reads, framing
side effects) is covered by `tests/test_serial.c` on the host side; the guest
proves only that `serial8250` keeps the framing.

Note `/dev/ttyS1` is `crw--w---- root:root`; the console login is root, no
password.

### End-to-end "type here, see it in ptx" test

`uart-framing.py` proves the guest *keeps* the framing. To prove characters
typed on the host actually **appear on the ptx screen**, use an echo loop and
`tests/test_uart_echo`:

```sh
scripts/vm/run.sh --detach --no-console-log
sleep 15
scripts/vm/uart-echo.py start --baud 9600 --framing "cs7 parenb -parodd -crtscts"
PTX_DEBUG=serial tests/test_uart_echo build/vm/com2.pty "Hello ptx"
scripts/vm/uart-echo.py stop
scripts/vm/run.sh --stop
```

`uart-echo.py` starts a guest loopback (`dd` reads ttyS1, writes it straight
back). `test_uart_echo` builds the session exactly as `ptx --serial` does
(`serial_attach` + reader thread + libvterm screen), writes the text, and
**asserts the characters are in the vterm screen cells**:

```
ptx-debug: serial -> 9 bytes   48 H 65 e ...
ptx-debug: serial <- 9 bytes   48 H 65 e ...
screen row 0: "Hello ptx"
traffic: tx=9 rx=9 bytes
OK: "Hello ptx" reached the ptx screen
```

### Debug tracing

Set `PTX_DEBUG` to trace the PTY/UART path:

| Value | Effect |
| --- | --- |
| unset / empty | silent |
| `1` or `*` | all categories |
| `serial` | `serial.c` open/termios + every byte on a `--serial` session |
| `pty` | every byte on the shell (forkpty) session |
| `serial,pty` | both |

Every message is prefixed `ptx-debug:`. `ptx_debug_bytes()` hexdumps each
chunk as it crosses the port, and `ptx_traffic_tx()`/`_rx()` expose byte
counters for tests. The termios line shows **both** what was requested and
what the driver kept, which is how a PTY's forced CS8/no-parity is visible at
a glance.

## Bridging / two-host-only ends

`scripts/vm/bridge.sh` cross-links `com2` with a second PTY
(`build/vm/ttyA.pty` / `build/vm/ttyB.pty`) via `socat` if you need to plug
in something other than a simple client.

## Important caveats

- QEMU's PTY backend **stops delivering data while the host slave side is
  closed**, and un-queues stale guest output on reconnect. Open the host side
  before the guest writes, and keep it open.
- In foreground mode, guest console output goes to the terminal. If QEMU is
  backgrounded with its stdio on `/dev/null`, the console bytes are dropped
  silently — that is why `--detach` uses a real PTY for COM1 and copies it to
  `console.log`.

## Why not `-serial mon:stdio`

`mon:stdio` muxes the monitor and one UART onto stdin/stdout. That is enough
for the console, but it cannot expose a second UART to a separate host
program, so the PTY approach is used here.

## Prerequisites

- `qemu-system-x86` (`extra/qemu-system-x86`)
- `socat` (`bridge.sh` only; `extra/socat`)
- `minicom` (`extra/minicom`; `tio` is AUR-only, avoid it), or use ptx itself
- `xorriso` (optional; enables `-kernel` boot), `python3` (for `--detach` and
  the smoke test)
- KVM (`/dev/kvm`)
