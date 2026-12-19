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

## Still open

- `[ptx]` `cols`/`rows` only affect the initial VTerm allocation; the window
  still opens at 720×400 and resize remains event-driven.
- Soft (XON/XOFF) flow control is not wired; only RTS/CTS.
