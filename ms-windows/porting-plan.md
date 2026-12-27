# Windows porting plan and checklist

This is the implementation roadmap for the Windows 11 x64 port. It assumes the
design in [architecture.md](architecture.md), [conpty.md](conpty.md), and
[build-system.md](build-system.md).

Status on branch `feature/windows-11-x64`: Phases 1–3 are implemented. With a
portable MSVC 14.44 + Windows SDK 10.0.26100 toolchain (official Build Tools
installer requires admin elevation), CMake/Ninja Debug and Release builds
succeed and all 7 Windows tests pass, including `test_conpty` against Windows
PowerShell. Verification with the Visual Studio generator and a normally
installed Build Tools instance is still pending.

## File-by-file portability audit

| File | Current POSIX dependency / issue | Planned Windows change |
| --- | --- | --- |
| `src/app.h` | `<sys/types.h>`, `int pty_master`, `pid_t shell_pid`. | Replace with `PtxPty *pty` from a new platform-neutral session header; keep `read_thread`, `serial_mode`, and the libvterm state. |
| `src/terminal.c` | `_POSIX_C_SOURCE`, `forkpty`, `access`, `execl`, `setenv`, `kill`, `waitpid`, fd reads/writes, shell fallback list. | Split into shared reader/normaliser/callbacks and `PtxPty` calls. Move spawn/write/resize/kill into `src/pty_posix.c`; Windows uses `ms-windows/src/pty_conpty.c`. Shell selection becomes platform-specific (Windows PowerShell on Windows). |
| `src/terminal.h` | Comments and API assume `app->pty_master`; `terminal_write` mentions EAGAIN. | Update comments; keep `terminal_spawn`, `terminal_start_reader`, `terminal_write`, `terminal_free` signatures (they operate on `TerminalApp`). |
| `src/layout.c` | `ptx_io_set_winsize(app->pty_master, ...)`. | Call `ptx_pty_resize(app->pty, ...)`. |
| `src/shim.c` | `_POSIX_C_SOURCE`, `<unistd.h>`, `<fcntl.h>`, `<sys/ioctl.h>`, `pipe`, `open`, `close`, `fcntl`, `ioctl`, `read`, `write`; uses `strdup`. | Move the POSIX fd helpers (`ptx_io_*`) to `src/io_posix.c` (compiled on POSIX only). Keep `shim.c` SDL3-only and portable; text lives in the selected backend (`ms-windows/src/text_dwrite.c` on Windows); use `ptx_strdup` instead of `strdup`. |
| `src/ptx_io.h` / `src/ptx.h` | Declares POSIX fd I/O as toolkit API. | Keep for POSIX serial/tests; add a separate platform-neutral `PtxPty` header rather than forcing ConPTY handles through `int fd`. |
| `src/main.c` | `<signal.h>`, `pid_t` fields, hardcoded Linux/macOS font paths, unconditional serial calls, `main()` entry. | Expose `ptx_main(argc, argv)`; add Windows font resolver and config path hooks; guard/reject serial on Windows with a clear message; POSIX keeps `main()`. Windows entry lives in `ms-windows/src/entry.c`. |
| `src/config.c` / `src/config.h` | `_GNU_SOURCE`, `getline`, `fmemopen`, `strdup`, `strndup`, `HOME`, `XDG_CONFIG_HOME`, `/etc/ptx/config`, `fopen` with UTF-8 paths. | Add portable string/line helpers (`ptx_strdup`, `ptx_strndup`, portable line reader over `FILE *`/memory); Windows config discovery via `%APPDATA%`/`%ProgramData%`; UTF-8-safe file open (`_wfopen`); keep parser grammar and keys unchanged. |
| `src/serial.c` / `src/serial.h` | POSIX `termios`/`cfmakeraw`, `speed_t`, fd-based. | Excluded from Windows v1 (`PTX_HAVE_SERIAL=0`); split `ptx_serial_baud_from_string` if needed by portable config parsing, or provide a small stub; `--serial`/`--serial-info` return a clear unsupported error. Win32 `DCB` backend is a later phase. |
| `src/selection.c` | Paste `PTX_PASTE_CR` turns CRLF into `\r\r`; copy emits LF. | Normalise CRLF/lone CR/lone LF correctly for paste; emit CRLF for Windows clipboard on copy. Add round-trip tests. |
| `src/input.c` | Portable; keyboard mapping is byte/VT based. | Verify AltGr/Ctrl+Alt, IME text, Ctrl+Shift+C/V; consider Ctrl+V paste for Windows. No Win32 API needed here. |
| `src/buffer.c`, `cell.c`, `render.c`, `boxdraw.c`, `scp.c`, `strutil.c`, widgets (`adjustment.*`, `range.*`, `scrollbar.*`, `orientable.*`, `ptx_draw.*`) | Pure C11/SDL; check for `strdup`/POSIX-only calls during compilation. | Expected to compile unchanged; add `ptx_strdup` where needed. |
| `src/menu.c` | Uses app/toolkit APIs only. | Compile unchanged. |
| `libvterm/` | Pure C99, no POSIX includes found; CMake builds a shared library. | Do not edit. Set `WINDOWS_EXPORT_ALL_SYMBOLS ON` on the `vterm` target on Windows so CMake produces `vterm.dll`/`vterm.lib` without a `.def` file. |
| `tests/*` | Many tests are POSIX-PTY or Linux-font-path specific. | Port the headless subset; add Windows font resolver to `test_blink`; add `test_conpty`; exclude POSIX PTY tests on Windows. |
| `CMakeLists.txt` | Single cross-platform build definition; currently requires `PkgConfig` and links POSIX `m`/`util` pieces. | Extend with `if(WIN32)` branches (vcpkg `CONFIG` packages, Windows sources, `WIN32_EXECUTABLE`, `WINDOWS_EXPORT_ALL_SYMBOLS`, x64 guard, output dirs, conditional tests). Keep Linux/macOS behavior unchanged. |
| `CMakePresets.json` (new, repo root) | No presets yet. | Add `windows-x64` configure preset (Visual Studio generator, `-A x64`, vcpkg toolchain/manifest/triplet/installed dir) and Debug/Release build/test presets; VS 2026 variant uses `Visual Studio 18 2026` + CMake 4.2+. |
| `build-ptx.sh` | POSIX CMake wrapper. | Leave unchanged for Linux/macOS; Windows uses `ms-windows/scripts/build.ps1` or `cmake --preset windows-x64`. |

## Compatibility helpers to add

Small, shared helpers avoid scattering `#ifdef _WIN32` through the app:

- `ptx_strdup` / `ptx_strndup` (MSVC `_strdup` / `_strndup`, POSIX
  `strdup`/`strndup`).
- A portable line reader for `config.c` that replaces `getline` on `FILE *`
  and avoids `fmemopen` for in-memory config tests.
- A platform path/config module: config directory discovery, `~` expansion,
  font candidate paths, and UTF-8 file open (`_wfopen` on Windows).
- `PtxPty` session interface plus POSIX and ConPTY implementations.
- `ms-windows/src/win32_compat.c/.h`: UTF-8 ↔ UTF-16 conversion, Win32 error
  formatting, environment block editing, and argument conversion for
  `wWinMain`.

## Phases

### Phase 0 — Design (this folder)

- Markdown design for target, ConPTY, build system, and porting plan.
- Exit criteria: review decisions in [README.md](README.md) are confirmed.

### Phase 1 — CMake Windows build skeleton and dependency bootstrap (implemented)

- Add `ms-windows/vcpkg.json`, `CMakePresets.json` (`windows-x64` preset), and
  `scripts/bootstrap-deps.ps1`, `scripts/build.ps1`, `scripts/test.ps1`.
- Extend the root `CMakeLists.txt` with `if(WIN32)`: Windows x64 guard,
  `find_package(SDL3 CONFIG REQUIRED)` (and `find_package(SDL3_ttf CONFIG
  REQUIRED)` only for the optional `sdl3_ttf` fallback),
  `WINDOWS_EXPORT_ALL_SYMBOLS ON` for `vterm`, and a shared runtime output
  directory. Move `find_package(PkgConfig REQUIRED)` into the non-Windows
  branch.
- Configure with the Visual Studio generator (`Visual Studio 17 2022`, `-A x64`
  via the preset) so CMake generates `ms-windows/build/ptx.sln` and
  `.vcxproj` files; vcpkg installs SDL3 into
  `ms-windows/vcpkg_installed/` through the toolchain (SDL3_ttf only when the
  `sdl3-ttf` feature is enabled).
- Build `vterm.dll` + `vterm.lib` from unmodified vendored libvterm.
- Exit criteria: `cmake --preset windows-x64` and `cmake --build` succeed with
  Visual Studio Build Tools; `ms-windows/build/ptx.sln` exists; `vterm.dll`
  links; a minimal test target includes SDL3 and calls `SDL_GetVersion()`.

### Phase 2 — Source portability, entry point, and SDL window (implemented)

- Extract POSIX PTY code into `src/pty_posix.c` behind `PtxPty`; update
  `app.h`, `terminal.c`, `layout.c`; keep Linux/macOS build working.
- Move POSIX fd helpers out of `shim.c`; add compat helpers for strings/config;
  guard serial out on Windows.
- Add `ms-windows/src/entry.c` (`wWinMain`, console attach, UTF-8 argv),
  `win32_compat.c`, Windows config/font discovery, and the Windows source
  branch in `CMakeLists.txt` (`WIN32_EXECUTABLE TRUE` for the generated
  `ptx.vcxproj`).
- Build `ptx.exe` against a temporary stub session backend (returns no data)
  to verify SDL init, window creation, font loading, and rendering; the stub is
  replaced by ConPTY in Phase 3.
- Exit criteria: Debug and Release `ptx.exe` launch, resize, render test text,
  and exit cleanly; headless tests (`test_utf8`, `test_widgets`,
  `test_scrollbar`, `test_boxdraw`, `test_config`, `test_blink` with Windows
  font) pass.

### Phase 3 — ConPTY and Windows PowerShell (implemented)

- Implement `ms-windows/src/pty_conpty.c` per [conpty.md](conpty.md): shell
  resolution, pipes, pseudoconsole, process creation, environment block,
  output reader, writer thread, resize, shutdown.
- Wire `terminal_spawn()` to the Windows backend; reject serial with a clear
  message.
- Add `tests/test_conpty.c`.
- Exit criteria: interactive Windows PowerShell works in ptx; `exit`, resize,
  Unicode, Ctrl+C, and window close all behave without deadlocks or lingering
  processes.

### Phase 4 — Polish and parity checks

- Clipboard CRLF handling and multi-line paste test.
- Keyboard/IME/AltGr and DPI checks; font fallback ordering.
- Config discovery and non-ASCII user profile test; `--help`/`--config`
  console output from cmd/PowerShell.
- Optional `PTX_SHELL` override, if accepted.
- Exit criteria: manual acceptance checklist below passes.

### Phase 5 — CI and documentation

- Add Windows 11 x64 CI job (bootstrap vcpkg, `cmake --preset windows-x64`,
  build Debug/Release, run `ctest -C <Config>`, smoke-launch `ptx.exe`).
- Add `.gitignore` entries for `ms-windows/.deps/`,
  `ms-windows/vcpkg_installed/`, `ms-windows/build/`.
- Update root `AGENTS.md` / docs to describe the Windows build and platform
  boundary once implementation lands.

## Test matrix

| Test | Windows v1 | Notes |
| --- | --- | --- |
| `test_utf8` | Yes | Pure libvterm; no window. |
| `test_widgets` | Yes | Pure widget model. |
| `test_scrollbar` | Yes | SDL dummy video driver. |
| `test_boxdraw` | Yes | SDL dummy video driver. |
| `test_text` | Yes | Backend-neutral font/layout/CPU-scene test; exercises the native DirectWrite backend on Windows. |
| `test_title` | Yes | SDL dummy video driver. |
| `test_buffer` | Yes | SDL dummy video driver. |
| `test_config` | Yes | The `/dev/ttyS1` fixture is only parsed as a string (never opened); port config path helpers and the test runs. |
| `test_blink` | Yes | Replace hardcoded Linux font path with shared Windows font resolver. |
| `test_conpty` (new) | Yes | Implemented: spawns Windows PowerShell via ConPTY, waits for prompt, checks output marker, resizes, tears down. |
| `test_cursor` | No (POSIX-only) | Uses `posix_openpt`/termios. Its screen-callback logic is covered indirectly; a ConPTY equivalent can be added later. |
| `test_serial` | No | POSIX `termios`/PTY. Deferred with serial backend. |
| `test_uart_echo` | No | QEMU/PTY serial harness. |

`scripts/test.ps1` wraps `ctest` (`ctest --preset windows-x64-test-release` or
`ctest --test-dir ms-windows/build -C <Config> --output-on-failure`) and prints
a summary. Test targets are console-subsystem executables so `ctest` captures
their output in CI.

## Manual acceptance checklist

- [ ] `ms-windows/scripts/build.ps1 -Configuration Debug` and `Release` both
      succeed from a clean checkout after `bootstrap-deps.ps1` (CMake configure
      uses the Visual Studio generator and Build Tools; no full Visual Studio
      IDE required).
- [ ] `ms-windows/build/ptx.sln` and generated `.vcxproj` files exist and open
      cleanly in full Visual Studio if installed (they are build output, not
      tracked).
- [ ] Launching `ptx.exe` from Explorer shows only the ptx window (no extra
      console window).
- [ ] Launching `ptx.exe --help` from `cmd.exe` and PowerShell prints help to
      the parent console; `--config` diagnostics appear there too.
- [ ] Shell is Windows PowerShell (`$PSVersionTable.PSEdition` is `Desktop`,
      version 5.1.x), not cmd.exe. A missing PowerShell produces a clear error,
      not a cmd.exe fallback.
- [ ] Prompt, typing, Enter, Backspace, arrows/history, Tab completion,
      Ctrl+C, `exit`, and Ctrl+Shift+C/V work.
- [ ] Non-ASCII text input/IME and Unicode file/path output render correctly.
- [ ] Resizing reflows PowerShell and full-screen TUIs (vim/opencode where
      installed); scrollback and scrollbar still work.
- [ ] Multi-line paste inserts exactly one line break per source line (no
      double Enter).
- [ ] `?2026` synchronized output and cursor blink still work.
- [ ] Closing the window while PowerShell is running exits cleanly with no
      lingering `powershell.exe`/console-host process.
- [ ] Config is discovered at `%APPDATA%\ptx\config`; `--config` and
      `%PTX_CONFIG%` override it; `%ProgramData%\ptx\config` is read first.
- [ ] `--serial` / `--serial-info` fail with a clear "not supported on Windows
      yet" message.
- [ ] 100%, 150%, and 200% display scaling remain legible and correctly hit-tested.

## Risks and open decisions

| Item | Risk / decision needed |
| --- | --- |
| Build Tools / generator version | Default preset targets VS 2022 Build Tools (`Visual Studio 17 2022`, `v143`). VS 2026 Build Tools (`Visual Studio 18 2026`, `v145`) needs CMake 4.2+ and a matching preset. Confirm which Build Tools release is primary. Official Build Tools installation requires administrator elevation; the portable MSVC/SDK + Ninja path (`build-portable.ps1`) covers non-admin machines. |
| `vterm.dll` exports | CMake's `WINDOWS_EXPORT_ALL_SYMBOLS` exports all global symbols from libvterm, which may include symbols ptx does not use. Verify the public API links cleanly; a `.def` or static `vterm.lib` remains a fallback if export hygiene matters. |
| ConPTY shutdown deadlocks | `ClosePseudoConsole` behavior differs between pre-24H2 (waits) and 24H2+ (returns immediately). The reader must keep draining while shutdown runs; stress-test with live shell, large output, and full-screen TUIs. |
| Console attach | `/SUBSYSTEM:WINDOWS` + `AttachConsole` gives no extra window from Explorer and CLI output from a terminal. Verify output redirection and non-ASCII console messages. |
| Input edge cases | AltGr/Ctrl+Alt, IME composition, `PtxEvent.text[32]` truncation, and Windows paste shortcuts need real-layout testing. |
| DPI/fonts | SDL logical coordinates and `FONT_SIZE 16.0f` may need scaling checks on high-DPI displays; font fallback paths must exist on every Windows 11 install. |
| Shell exit behavior | v1 keeps the window open after the shell exits for POSIX parity; confirm whether Windows should auto-close instead. |
| `PTX_SHELL` override | Useful for tests and `pwsh.exe`, but adds a configuration surface; confirm whether to include in v1. |
| Serial | Deferred; `serial.c` termios code and tests remain POSIX-only until a Win32 `DCB` backend is designed. |
| Dependency updates | vcpkg baseline and bootstrapped vcpkg commit must be bumped together; document and test the update process. |
