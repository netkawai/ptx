---
title: "Windows serial backend (--serial COMx) and QEMU ARMv7 test script"
date: 2026-12-28T00:00:00
category: feature
related: [windows, serial, qemu]
sources: [N]
original_query: "implement serial port mode ptx with COM4 (loopback peer COM3), then download QEMU armv7 + ARMv7 generic Linux kernel, boot it on the COM port and test ptx"
---

# Windows serial backend and QEMU ARMv7 harness

## Decision

Implement the Win32 serial backend behind the existing `serial.h` API and the
`PtxPty` session abstraction, instead of stubbing serial on Windows.

- `ms-windows/src/serial_win32.c`:
  - Opens `\\.\COMx` with `CreateFileW`, configures the DCB from
    `PtxSerialConfig` (baud, 5-8 data bits, none/even/odd parity, 1/2 stop
    bits, RTS/CTS flow control), and sets `COMMTIMEOUTS` for immediate-return
    reads and a bounded write timeout.
  - Implements `ptx_serial_configure`, `ptx_serial_read_config`,
    `serial_attach`, `serial_describe`, `serial_cleanup`.
  - Implements `ptx_io_open` / `ptx_io_close` on Windows via CRT descriptors
    (`_open_osfhandle`/`_close`) so `--serial-info` works unchanged.
- `ms-windows/src/win32_pty.h` + `ms-windows/src/pty_conpty.c`:
  - `PtxPty` now has a serial mode (`ptx_pty_from_serial(HANDLE)`), sharing the
    same reader thread and libvterm path as ConPTY.
  - Serial read returns `AGAIN` on a 0-byte immediate read; writes retry
    partial writes; shutdown sets EOF and cancels pending I/O; free closes the
    port handle.
- `src/main.c`: removed the Windows `--serial` / `--serial-info` rejection and
  enabled the same probe path as POSIX.
- `CMakeLists.txt`: dropped the unused `PTX_HAVE_SERIAL=0` definition and
  added `tests/test_serial_win32.c`.

## Verification

- Windows portable MSVC/Ninja Release build is clean.
- `ctest --test-dir ms-windows/build-portable` passes **11/11**, including the
  new `serial_win32` test.
- `tests/test_serial_win32.c` covers DCB round-trips on COM4 (8N1, 7E1, 7O1,
  8N2; 9600/115200/2,000,000 baud; RTS/CTS on/off), missing-device failure,
  and terminal_write -> COM3 peer echo -> vterm screen for 8N1, 7E1, 2 Mbps
  and RTS/CTS.
- Simple loopback check: `serial_echo.exe COM3` + .NET `SerialPort COM4`
  echoed `Hello COM4 echo test\r\n` byte-for-byte.
- `ptx --serial-info COM4` reports the requested settings.
- QEMU ARMv7 test: `scripts/diagnostics/qemu-arm/run-qemu-arm.ps1` downloads
  QEMU for Windows and Alpine ARMv7 `vmlinuz-lts` + `initramfs-lts`, appends
  an overlay `/init` (runs `busybox --install -s`, mounts `/proc`, `/sys`,
  `/dev`, then execs `/bin/sh`), boots `-M virt -cpu cortex-a15`, and connects
  QEMU's serial console to COM4 while `ptx --serial COM3` runs on the other
  end. ptx showed the full Alpine Linux 7.3.9-0-lts boot log, `/bin/sh` prompt
  and window title `serial - COM3 - 80x24`; typing `cat /proc/version` in ptx
  returned `Linux version 7.3.9-0-lts (buildozer@build-3-25-armv7) ... #1-Alpine SMP 2026-12-15 07:12:22`.

## Notes

- QEMU's Windows host-serial chardev calls `CommConfigDialogA`, whose
  `GetDefaultCommConfigA` DCB has `XonChar == XoffChar == 0`; the
  virtualserial2um driver rejects that in `IOCTL_SERIAL_SET_CHARS`, so direct
  `-chardev serial,path=COM4` fails with `Failed SetCommState`. The script
  therefore opens COM4 via .NET `SerialPort` (a valid DCB) and bridges it to a
  loopback TCP chardev for QEMU. Either COM port in the null-modem pair works;
  the script defaults to QEMU on COM4 and ptx on COM3.
- `scripts/diagnostics/qemu-arm/run-qemu-arm.ps1` caches downloads under
  `%LOCALAPPDATA%\ptx\qemu-arm` and needs 7-Zip to extract the QEMU installer.
