---
title: "macOS PTY read returning 0 must be treated as no data, not EOF"
date: 2026-12-24T00:00:00
category: portability
related: [apple-mac]
sources: [N]
original_query: "checkout feature/windows-11-x64, run tests, verify no regression on macos"
---

# macOS PTY read returning 0 is not EOF

## Symptom

On the `feature/windows-11-x64` branch, `ctest` on macOS failed in `test_cursor`
(`wait_visible(&app, 0)` timed out, and a rerun failed earlier at the initial
`wait_visible(&app, 1)`), while the other seven tests passed.

## Cause

The Windows branch extracted the POSIX PTY into `src/pty_posix.c`.
`ptx_pty_read()` mapped a `read()` return of `0` to `PTX_PTY_READ_EOF`, so the
reader thread exited immediately:

```c
if (n == 0) return PTX_PTY_READ_EOF;
```

On macOS, a non-blocking tty read can return `0` when no data is available,
especially with `VMIN=0`/`VTIME=0` (which `serial.c` sets). The old
`ptx_io_read()` treated `n <= 0` as "no data" and kept polling, so this was a
regression introduced by the refactor. It affected both the PTY tests and idle
serial sessions on macOS.

## Fix

Treat `n == 0` as `PTX_PTY_READ_AGAIN` in `src/pty_posix.c`; teardown still
stops the loop through `app->running`, matching the previous behaviour.

## Verification on macOS

- `./build-ptx.sh` builds cleanly.
- `ctest --test-dir build --output-on-failure`: **8/8 pass**.
- `test_cursor` repeated 5 times: all pass.
- `PTX_DEBUG=serial ./build/test_serial`: passes (including the 200 KiB
  2 Mbps transfer and hex-dump tracing).
- `ptx --serial-info` on a PTY reports 2,000,000 baud 7E2 RTS/CTS.
- Headless `ptx` launch under `SDL_VIDEO_DRIVER=dummy` starts the shell and
  exits cleanly on SIGTERM.
