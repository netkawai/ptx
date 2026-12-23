---
title: "macOS fixes: arbitrary serial baud rates and portable test font lookup"
date: 2026-12-22T00:00:00
category: portability
related: [apple-mac]
sources: [N]
original_query: "I updated more in Linux environment, check those fixes are worked in macos environment as well"
---

# macOS portability of the serial and blink fixes

## Symptoms

Running `ctest` on macOS after the Linux-side serial/cursor/blink work failed
two of eight tests:

1. `serial`: the UART matrix aborted at the first 2,000,000 baud case
   (`got.baud == cases[i].baud`). macOS `<termios.h>` only defines `B*`
   constants up to `B230400`, so `baud_to_speed()` returned `0` for
   460800–2000000 and silently left the previous speed in place.
2. `blink`: `ptx_font_new()` failed because the test hard-coded the Linux font
   path `/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf`.

## Fixes

- `src/serial.c`: Darwin `speed_t` values are the numeric baud rates
  themselves, so `baud_to_speed()` returns `(speed_t)baud` for all supported
  rates on `__APPLE__`. This lets PTYs and standard UARTs use `tcsetattr`
  directly, including 2 Mbps. For real macOS UARTs that reject or clamp a
  non-standard rate in `tcsetattr`, `configure_termios()` falls back to
  `IOSSIOSPEED` (`<IOKit/serial/ioss.h>`), but only when the termios read-back
  did not keep the requested rate — PTYs reject that ioctl with `ENOTTY`.
- `tests/test_blink.c`: tries the same platform-appropriate monospace font
  candidates as `src/main.c` (macOS Courier New/Menlo/Monaco, Linux Adwaita/
  Liberation/DejaVu/Noto) instead of a single Linux path.

## Verification on macOS

- `./build-ptx.sh` builds cleanly with no new warnings.
- `ctest --test-dir build --output-on-failure`: **8/8 pass** (widgets,
  scrollbar, boxdraw, serial, config, cursor, blink, utf8).
- `PTX_DEBUG=serial ./build/test_serial` exercises the fixed 161-byte
  `ptx_debug_bytes()` line buffer across the 200 KiB transfer without
  aborting.
- `build/ptx --config <2M 7E2 RTS/CTS> --serial-info <pty>` reports the
  requested 2,000,000 baud, 7 data bits, even parity, 2 stop bits and RTS/CTS
  back from the device.
