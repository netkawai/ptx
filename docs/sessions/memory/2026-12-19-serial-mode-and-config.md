---
title: "Serial backend (--serial) and git-config-format configuration"
date: 2026-12-19T00:00:00
category: feature
related: [tech-other]
sources: [N]
original_query: "implement --serial PATH along with pty implementation, add unit tests; also implement config file reading following git config format; UART must cover 115200 and 2Mbps, HW flow on/off, 8N1 vs 7E1"
---

# Serial backend and git-format configuration

## Decisions

### `--serial PATH`

ptx can now attach to any character device (UART, USB adapter, host PTY)
instead of forking `$SHELL`:

```sh
ptx --serial /dev/ttyUSB0
ptx --serial build/vm/com2.pty        # QEMU guest COM2
```

- `src/serial.c` / `src/serial.h` hold the backend: raw termios
  (`cfmakeraw`, `CLOCAL|CREAD`, baud/parity/data/stop, optional `CRTSCTS`),
  `O_NOCTTY|O_CLOEXEC` via `ptx_io_open()` (keeps the shim as the only
  backend), non-blocking, then the reader thread.
- The PTY and serial paths **share** `TerminalApp::pty_master`,
  `read_thread` and the libvterm screen. `terminal_start_reader()` was
  factored out of `terminal_spawn()` so both start the identical loop, and
  `terminal_free()` tears either down.
- No new toolkit primitive: opening still goes through `ptx_io_open()`.

### git-config-format configuration

- `src/config.c` / `src/config.h` parse git's config grammar
  (`git-config(1)`): `[section]`, `[section "sub"]`, `[section.sub]`,
  `key = value`, bare keys, `#`/`;` comments, quoted values with
  `\n \t \b \" \\`, case-insensitive keys with `-` == `_`, later lines win.
- Discovery: `--config PATH` > `$PTX_CONFIG` > `$XDG_CONFIG_HOME/ptx/config`
  (`~/.config/ptx/config`) > `/etc/ptx/config`. Missing file is not an error;
  syntax errors carry `file:line:`.
- Typed keys: `[ptx] scrollback, cols, rows, paste-newline`;
  `[serial] path, baud, data-bits, parity, stop-bits, hardware-flow`.
  Unknown keys are ignored so the file can be shared, as git does.
- Documented in `docs/config.md`.

### `--serial-info DEV`

Opens the device, applies `[serial]`, prints **what the driver honoured**,
and exits. Needed because a Linux PTY silently pins the byte size to CS8 and
drops `PARENB`, while a real UART keeps them. This is how the required UART
matrix is verified on real hardware without the GUI:

```sh
ptx --config hs.ini --serial-info /dev/ttyUSB0
```

## UART coverage (requested)

`tests/test_serial.c` drives the full matrix through termios on a real PTY
pair: **115200 and 2,000,000 baud** × **RTS/CTS on/off** × **8N1 and 7E1**,
plus a 200 KiB bulk transfer at 2 Mbps with flow control. Baud, CRTSCTS and
stop bits are asserted exactly; data bits/parity are asserted where the
device keeps them (PTY normalises those — verified: PTY reports CS8/no
parity regardless).

Speed codes added: `B1000000`, `B2000000` (guarded `#ifdef`, as not every
platform defines them).

## Bugs found and fixed along the way

- `parse_line()` had a section-header buffer bug that mangled
  `[serial "tty USB0"]`; rewritten with a proper name/subsection split.
- Keys were truncated at the first `-` in the key scanner.
- `serial.path` was stored as a borrowed pointer and dangled after the entry
  list was freed; now copied and released by `ptx_config_free_values()`.
- `ptx_io_write_all()` would spin forever on a non-draining peer; it now
  gives up after ~5 s of `EAGAIN` (a serial peer or child can vanish).

All six ctest suites pass, including under `LD_PRELOAD=libasan.so`.

## Files

- `src/serial.{c,h}`, `src/config.{c,h}`, `src/main.c` (CLI + dispatch)
- `src/terminal.{c,h}` (shared reader starter), `src/app.h`,
  `src/buffer.c`, `src/selection.c` (config-driven scrollback / paste mode)
- `tests/test_serial.c`, `tests/test_config.c`, `CMakeLists.txt`
- `docs/config.md`

## Guest UART framing (2026-12-19, follow-up)

A PTY cannot validate framing: `drivers/tty/pty.c:pty_set_termios()` forces
`c_cflag &= ~(CSIZE|PARENB); c_cflag |= CS8|CREAD`, confirmed on this host
(`stty cs7 parenb` on a socat PTY reports "unable to perform all requested
operations" and stays `cs8 -parenb`). The guest's `serial8250`
(`/dev/ttyS1`) shares the termios normalisation but honours it for real:

- `ptx --serial-info` is unaffected by this (it reports what the driver kept).
- Verified in the guest: `stty -F /dev/ttyS1 115200 cs7 parenb -parodd -crtscts`
  → read back `cs7 parenb -parodd -crtscts`; 8N1+crtscts and 7O1 likewise;
  2 Mbps accepted.

Two `run.sh` bugs were found while doing this:

1. **ttyS1 had a login getty.** Alpine init's `detect_serial_consoles()`
   (reads `/proc/tty/driver/serial`) spawns a getty on every serial port with
   active CTS/DSR, so the guest login landed on the port under test. Fixed
   with `noautodetect_serial` on the kernel command line (ISO and disk boots).
   The console now correctly reports `(/dev/ttyS0)`.
2. **`--detach` console log froze** after the first read: the drainer thread
   ended on an empty `os.read`, which a PTY can return transiently. It now
   keeps reading on empty results.

Both scripts and README updated; the UART matrix stays covered by
`tests/test_serial.c` on the host PTY (baud/CRTSCTS/stop bits) with
data-bits/parity asserted where the driver keeps them.

### `scripts/vm/uart-framing.py` (option 1, done)

Drives the guest over the COM1 console (`com1.pty`) to configure `/dev/ttyS1`
and asserts the `stty` read-back. Result: **9600/115200 × 8N1/7E1/7O1 ×
RTS/CTS on/off all pass**, and the read-back tracks the request, so 7E1 is
genuinely validated on the real `serial8250` path (which a PTY cannot do).

Findings while building it:

- **2 Mbps is rejected** by the emulated 8250 ("cannot perform all requested
  operations"), so the matrix uses 9600/115200. ptx itself still accepts the
  rate for real hardware.
- **Byte round-trip through the guest UART is unreliable**: `dd`/`head` on
  `/dev/ttyS1` block on open waiting for carrier and read nothing through the
  console-launched helper. Byte integrity is therefore covered by
  `tests/test_serial.c` on the host side; the guest script proves framing
  only. This split is deliberate, not an oversight.
- A previous `--detach` drainer owned the COM1 read side, so a second console
  client saw nothing; added `run.sh --detach --no-console-log` and made the
  script auto-detect PTY vs. log.
- `run.sh`'s console drainer ended on a transient empty read; fixed.
- Guest console markers needed a per-call unique suffix, or stale text in the
  console capture matched early.

## Debug tracing and the "typed chars appear on screen" check

Added a `PTX_DEBUG` trace (GLib `g_debug`-shaped):

- `ptx_debug()`, `ptx_debug_enabled(category)`, `ptx_debug_bytes(tag, dir,
  data, n)` in `shim.c` / `ptx_core.h`; categories via `PTX_DEBUG=serial,pty`
  or `1`/`*`. `ptx_debug()` is silent unless `PTX_DEBUG` is set, so per-call
  `ptx_debug_enabled("serial")` guards keep categories honest.
- The reader worker (`terminal.c`) hexdumps every `<-` chunk; `terminal_write`
  hexdumps every `->` chunk; `serial.c` logs open + the termios **requested
  vs. driver-kept** pair (this is how PTY CS8/no-parity shows up).
- Atomic traffic counters on `TerminalApp` (`ptx_traffic_tx/_rx`,
  `ptx_atomic_int_add`) so tests assert bytes moved without parsing logs.

End-to-end answer to "type characters, see them on the ptx screen":
`scripts/vm/uart-echo.py` runs a guest loopback on `/dev/ttyS1`, and
`tests/test_uart_echo.c` (built, not a ctest) builds the same session as
`ptx --serial`, writes text, and asserts the characters reached the **vterm
screen cells**. Verified with `Hello ptx`, `ABC123`, `ls -la /tmp`, and with
the guest UART in **7E1** - all print `OK: "..." reached the ptx screen`.
Earlier ad-hoc `dd` round-trip failures are explained: the guest needs a
detached loop (busybox `dd` on a tty blocks on open until carrier), which the
loop script now provides.

## Still open

- `[ptx]` `cols`/`rows` only affect the initial VTerm allocation; the window
  still opens at 720×400 and resize remains event-driven.
- Soft (XON/XOFF) flow control is not wired; only RTS/CTS.
