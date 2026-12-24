# ConPTY and Windows PowerShell

This document designs the Windows shell session. It covers the default shell,
ConPTY handle and thread ownership, the spawn sequence, I/O, resize, shutdown,
and failure handling. The `PtxPty` boundary is described in
[architecture.md](architecture.md).

## Why ConPTY

ConPTY (the Windows Pseudoconsole) is the Windows PTY mechanism. The host
creates a pseudoconsole, attaches a child process to it, and exchanges a UTF-8
VT byte stream over two pipes:

```
 host (ptx)                                            pseudoconsole + child
 ──────────                                            ────────────────────
 input_write  ── WriteFile(UTF-8 keys/VT) ──▶  [ ConPTY ]  ──▶ PowerShell stdin
 output_read  ◀── ReadFile(UTF-8 VT) ───────  [ ConPTY ]  ◀── PowerShell stdout
```

The child sees a real console (console APIs work for PowerShell and console
programs); ConPTY translates between those APIs and the VT stream ptx already
parses with libvterm. This is the same stream format ptx handles on POSIX, so
the reader, `scp.c` normaliser, libvterm callbacks, scrollback, and renderer
do not need a Windows-specific variant.

ConPTY is available on Windows 10 1809 and later. The target is Windows 11
x64, so the API is always present; no runtime lookup is required. Link
`kernel32.lib`; the functions are declared through `<windows.h>`
(`ConsoleApi.h` via `WinCon.h`).

## Default shell: Windows PowerShell

Resolve the default shell explicitly:

1. If an optional `PTX_SHELL` override is set and non-empty, use it. (Proposed
   for tests and for users who want `pwsh.exe`; it must be a full executable
   path, not a bare name.)
2. Otherwise resolve `%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe`.
   Use `GetSystemDirectoryW()` to build the path (a 64-bit ptx process gets the
   64-bit `System32`), or `GetWindowsDirectoryW()` plus
   `System32\WindowsPowerShell\v1.0\powershell.exe`.
3. Verify the executable exists with `GetFileAttributesW()`. If it is missing,
   fail `terminal_spawn()` with a clear error naming the path.

**Never fall back to `cmd.exe` or `%ComSpec%`.** `%ComSpec%` points at cmd.exe
and is not a shell preference on Windows. `pwsh.exe` (PowerShell 7) is not
inbox on Windows 11 and is not the default either; it is only reachable through
the explicit override.

Command line:

```
"C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo
```

- `-NoLogo` suppresses the copyright banner; the user profile still loads.
- Do not pass `-l` (that is not a Windows PowerShell 5.1 option) and do not
  pass `-NoProfile` by default.
- Build the command line with Windows quoting rules (`CommandLineToArgvW`
  compatible); quote the executable path and the override path when needed.
  `CreateProcessW` may modify the command-line buffer, so pass a writable
  `wchar_t` copy.

### Environment and working directory

- Inherit the parent environment, then set `TERM=xterm-256color`, matching the
  POSIX shell behavior and helping console tools (vim, git, MSYS/Cygwin tools)
  choose VT output. Replace any existing `TERM` case-insensitively (Windows
  environment names are case-insensitive).
- Build a sorted Unicode environment block from `GetEnvironmentStringsW()`,
  update or append `TERM=...`, keep the block double-NUL terminated, and pass
  it with `CREATE_UNICODE_ENVIRONMENT`. Free the parent block with
  `FreeEnvironmentStringsW()`, and free the new block with the matching
  allocator (`LocalFree` if built with `LocalAlloc`) after `CreateProcessW()`
  returns.
- Do not set `WT_SESSION` or other Windows Terminal-specific variables; ptx is
  not Windows Terminal.
- Inherit the current working directory (`lpCurrentDirectory = NULL`) for
  parity with POSIX. (Starting in `%USERPROFILE%` when launched from Explorer
  can be a later product decision.)

### Initial size

`CreatePseudoConsole()` requires the initial character dimensions. Use
`app->rows` and `app->cols` (defaults 24 × 80, or the configured values).
`main()` calls `terminal_spawn()` before the first `recompute_layout()`, so
the initial size is a reasonable default and the first layout pass sends a
`ResizePseudoConsole()` with the real window grid.

## Spawn sequence

All handles are created in `ms-windows/src/pty_conpty.c`. Use a single cleanup
path (`goto cleanup`) so every failure closes whatever was created.

1. **Create the two pipes.**
   - `CreatePipe(&input_read, &input_write, NULL, 0)` — host writes
     `input_write`; ConPTY reads `input_read`.
   - `CreatePipe(&output_read, &output_write, NULL, 0)` — ConPTY writes
     `output_write`; host reads `output_read`.
   - Use `NULL` security attributes (non-inheritable handles) and pass
     `bInheritHandles = FALSE` to `CreateProcessW`, so the child cannot inherit
     host pipe ends.
2. **Create the pseudoconsole.**
   - `COORD size = { (SHORT)cols, (SHORT)rows };`
   - `HRESULT hr = CreatePseudoConsole(size, input_read, output_write, 0, &hpc);`
   - Check `FAILED(hr)`. `PSEUDOCONSOLE_INHERIT_CURSOR` is not used.
3. **Build the process attribute list.**
   - Zero a `STARTUPINFOEXW`, set `StartupInfo.cb = sizeof(STARTUPINFOEXW)`.
   - Call `InitializeProcThreadAttributeList(NULL, 1, 0, &bytesRequired)` to
     get the size, allocate the list, call it again.
   - `UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
     hpc, sizeof(hpc), NULL, NULL)`.
4. **Create the shell process.**
   - Zero a `STARTUPINFOEXW`, set `StartupInfo.cb = sizeof(si)`,
     `StartupInfo.dwFlags = STARTF_USESTDHANDLES` with the three standard
     handles left NULL, and `si.lpAttributeList = attrs`. The
     `STARTF_USESTDHANDLES` flag is essential: without it, `CreateProcessW`
     duplicates the host's standard handles into the console child, so the
     shell bypasses the pseudoconsole and writes to the parent console (most
     visible when ptx itself is launched from a terminal or has redirected
     stdout/stderr).
   - `CreateProcessW(shell_path, mutable_cmdline, NULL, NULL, FALSE,
     EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
     env_block, NULL, &si.StartupInfo, &pi)`.
   - `lpApplicationName` is the resolved PowerShell path; `lpCommandLine` is
     the quoted path plus `-NoLogo` (or the override command).
   - On failure, report `GetLastError()` with `FormatMessageW` converted to
     UTF-8 in a `PtxError`.
5. **Drop creation-only resources.**
   - Close `input_read` and `output_write` after `CreateProcessW` succeeds, as
     recommended by the pseudoconsole documentation, so only ConPTY holds the
     child-side ends.
   - Close `pi.hThread`; keep `pi.hProcess` for exit waiting/termination.
   - Call `DeleteProcThreadAttributeList()` and free the attribute list.
6. **Start the session threads.**
   - Initialize the input queue and start `PTY_Writer` (unless it is started
     lazily on first write; starting it here makes ownership simpler).
   - Return the `PtxPty` to `terminal_spawn()`, which calls
     `terminal_start_reader()` to start the existing `PTY_Reader` thread. That
     reader will block in `ReadFile(output_read, ...)`.

Failure cleanup: close `input_write`, `output_read`, and `pi.hProcess` if
opened; close `input_read`/`output_write` if still open; free the attribute
list and environment block. On a failure **before** `CreateProcessW()`
succeeds, also call `ClosePseudoConsole(hpc)` if `hpc` exists; there is no
client to show an error dialog. Once `CreateProcessW()` succeeds, treat the
session as live and always use the normal shutdown path: closing the
pseudoconsole while the hosted process is still starting can produce a
`0xc0000142` error dialog in the client.

## I/O and threading

The pseudoconsole documentation recommends servicing the two communication
channels on separate threads: servicing both synchronously on one thread can
deadlock when one buffer fills while a blocking call is pending on the other.
The Windows backend therefore has one reader (owned by `terminal.c`) and one
writer (owned by the `PtxPty`).

### Output reader

- Runs as the existing `PTY_Reader` thread; calls `ptx_pty_read()`.
- `ReadFile(output_read, buf, chunk, &n, NULL)` blocks until output arrives,
  the pipe breaks, or the handle is closed/cancelled. Use a chunk size of
  4 KiB (matching `PTY_READ_SIZE`) or 8 KiB if profiling shows a benefit.
- On success, return a `PtxBytes` chunk with status `DATA`; `terminal.c` runs
  the normal pipeline (`PTX_DEBUG=pty` dump, counters, `scp.c` rewrite,
  `?2026` signals, `vterm_input_write` under `vterm_lock`, mark dirty).
- Treat `ERROR_BROKEN_PIPE`, `ERROR_PIPE_NOT_CONNECTED`, `ERROR_NO_DATA`, and
  `ERROR_OPERATION_ABORTED` as `EOF`/session end; other errors become
  `PTX_PTY_READ_ERROR` (logged once with `FormatMessageW`). The reader exits
  on `EOF`/error rather than spinning.
- If PowerShell exits on its own, the output pipe breaks and the reader exits.
  The ptx window stays open showing the final screen, matching POSIX behavior.
  Input writes after that fail and are discarded.

### Input writer

- `terminal_write()` is called on the main thread (key input, paste, menu
  actions). It must never block on a full pipe: a large paste or a shell that
  is not reading stdin would freeze the UI.
- `ptx_pty_write()` copies bytes into a mutex-protected FIFO queue and wakes
  the writer thread. The writer thread pops chunks and loops on
  `WriteFile(input_write, ...)` handling partial writes.
- Bound the queue (for example 1 MiB) so a runaway writer cannot grow memory
  without limit; if full, drop the newest input and log a warning under
  `PTX_DEBUG=pty`. Normal typing is tiny; paste is the only large input.
- On `ERROR_BROKEN_PIPE` / `ERROR_NO_DATA` / `ERROR_OPERATION_ABORTED`, stop
  the writer, mark the input closed, and discard queued bytes. Do not treat
  this as an application error.
- ConPTY input is UTF-8 VT data, so ptx's existing byte stream from
  `handle_key()`, `PTX_EVENT_TEXT`, and `paste_clipboard()` can be enqueued
  unchanged. No UTF-16 conversion is done on the pipe.

### Resize

`recompute_layout()` calls `ptx_pty_resize(app->pty, rows, cols, w, h)`.
Windows implementation:

- Clamp to valid `COORD` range (`>= 1`, `<= SHRT_MAX`).
- If the grid size equals the last size sent, return success without calling
  the API (layout can fire repeatedly for pixel-only changes).
- Otherwise call `ResizePseudoConsole(hpc, (COORD){ .X = (SHORT)cols,
  .Y = (SHORT)rows })`; check `SUCCEEDED(hr)`, remember the new size, and log
  failures as warnings without aborting the session.
- The call is made on the main thread while the reader and writer threads are
  active. ConPTY may emit reflow output as a result; the reader drains it and
  libvterm is resized under `vterm_lock` first by `recompute_layout()`.

## Teardown

`ClosePseudoConsole()` sends `CTRL_CLOSE_EVENT` to connected clients and
terminates attached processes. Its behavior differs across Windows 11
versions:

- On Windows 11 24H2 (build 26100) and later, `ClosePseudoConsole()` returns
  immediately to avoid deadlocks.
- On earlier Windows 11 versions it waits until the pseudoconsole exits, and
  it can wait indefinitely if the output pipe is not drained.

Therefore the output reader must remain alive and draining while
`ClosePseudoConsole()` is called, and `ClosePseudoConsole()` must never be
called on the reader thread. The main thread performs teardown after the UI
loop ends.

`ptx_pty_shutdown(pty)` sequence:

1. Mark the session as closing so new `ptx_pty_write()` calls are ignored.
   Signal the writer queue to stop.
2. Call `ClosePseudoConsole(hpc)` on the main thread while the output reader is
   still reading `output_read`. The reader drains any final frame and sees
   `ERROR_BROKEN_PIPE` once ConPTY closes its output end. Closing the
   pseudoconsole also breaks the input pipe, which unblocks a writer that is
   stuck in `WriteFile`.
3. Join the writer thread. If it was blocked in `WriteFile`, try
   `CancelSynchronousIo(writer_thread_handle)` before or after step 2 so it
   returns promptly. (Create the writer with `CreateThread`, or keep a thread
   handle, so cancellation is available.) Do not close `input_write` from
   another thread while a write may still be in flight; it is closed in
   `ptx_pty_free()` after the writer has joined.
4. Wait for `pi.hProcess` with a bounded timeout (for example 2 seconds). If it
   has not exited, call `TerminateProcess(pi.hProcess, 1)` and wait briefly.
   Close `pi.hProcess`. `ClosePseudoConsole` is documented to terminate
   attached clients, so this is a safety net.
5. Set `hpc = NULL`; leave `output_read` open until the reader thread has been
   joined by `terminal_free()`.

Then `terminal_free()` joins `app->read_thread`, and calls
`ptx_pty_free(pty)` to close `input_write`/`output_read` (whichever remain),
destroy the queue mutex/condition, and free the struct.

This two-step shutdown avoids the classic ConPTY deadlocks: the reader is not
joined before the pseudoconsole is closed, the closer is not the reader, and
the writer is never left blocked on a handle closed by another thread.

## Error reporting

- `CreatePseudoConsole` and `ResizePseudoConsole` return `HRESULT`. Convert
  failures with `HRESULT_CODE`/`HRESULT_FROM_WIN32` as appropriate and format
  the Win32 message with `FormatMessageW(..., FORMAT_MESSAGE_FROM_SYSTEM |
  FORMAT_MESSAGE_IGNORE_INSERTS, ...)`, then convert UTF-16 to UTF-8 for
  `PtxError` / `ptx_warning`.
- `CreateProcessW`, `CreatePipe`, and attribute-list APIs report via
  `GetLastError()`. Include the shell path and, when relevant, the command line
  in the error message so a missing PowerShell or a bad `PTX_SHELL` override is
  diagnosable.
- Keep `PTX_DEBUG=pty` tracing working: input/output bytes still pass through
  `ptx_debug_bytes()` in `terminal.c`, so the existing hex-dump diagnostics
  apply unchanged.

## Test plan

A dedicated `tests/test_conpty.c` (console subsystem) should exercise the
Windows backend without a window:

- Spawn the real default shell and assert output eventually contains a
  PowerShell prompt or a known marker; confirm the executable is Windows
  PowerShell (`$PSVersionTable.PSEdition` / `PSVersion` via a command).
- Write a command, read its output through the reader pipeline, and assert
  cells contain the expected text (including non-ASCII/Unicode text).
- Resize the pseudoconsole and confirm `ResizePseudoConsole` succeeds and
  subsequent output reflects the new width.
- Send `exit`, confirm the output reader reports EOF and teardown completes
  without hanging.
- Tear down a live session (shell still running) and assert no writer/reader
  deadlock and no remaining child process.
- Failure paths: missing shell path, bad `PTX_SHELL`, pipe creation failure
  (where injectable), and repeated shutdown/free calls.
- For deterministic byte-level tests, allow `PTX_SHELL` to point at a small
  console-subsystem probe executable that echoes stdin and emits known VT
  sequences, so the test does not depend on PowerShell profile contents.

Manual acceptance checks (run in Windows 11 x64):

- Prompt is Windows PowerShell, not `cmd.exe`; `$PSVersionTable` reports
  Windows PowerShell 5.1.
- Arrow keys/history, Tab completion, Ctrl+C, Ctrl+D/`exit`, and PSReadLine
  editing work.
- Multi-line paste sends one Enter per line (no doubled newlines).
- Resizing reflows PowerShell and full-screen programs.
- Closing the window while PowerShell is running leaves no lingering
  `powershell.exe` or `conhost.exe`/OpenConsole process.
