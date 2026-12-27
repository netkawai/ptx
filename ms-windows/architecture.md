# Windows architecture

This document describes how Windows support is layered onto ptx without
forking the application or weakening the existing abstractions. See
[README.md](README.md) for scope and [porting-plan.md](porting-plan.md) for the
file-by-file checklist.

## Principles

1. **One application, two platform backends.** `main.c`, `render.c`,
   `input.c`, `buffer.c`, `menu.c`, `selection.c`, `config.c`, and the widgets
   remain shared. Platform differences live behind the toolkit/session
   boundary.
2. **No Win32/DirectWrite types in high-level code.** Only `ms-windows/src/`
   may include `<windows.h>` or call Win32/DirectWrite APIs;
   `ms-windows/src/text_dwrite.c` is the only file that names DirectWrite.
   Text is drawn through the selected backend behind `ptx_text.h`.
   `terminal.c` and `layout.c` talk to a `PtxPty` object, not to file
   descriptors, `pid_t`, or `HPCON`.
3. **Keep the SDL toolkit layer.** The SDL3 window/renderer/scene layer in
   `src/shim.c` runs on Windows, and text is composited through the SDL3
   renderer. Windows defaults to native DirectWrite
   (`ms-windows/src/text_dwrite.c`); SDL3_ttf (`src/text_sdlttf.c`) remains an
   optional fallback. The POSIX-only I/O helpers move out so `shim.c` stays
   portable.
4. **Keep Linux/macOS working.** POSIX `forkpty` moves into a POSIX backend
   behind the same `PtxPty` interface. No POSIX behavior is intended to change.
5. **Windows 11 x64 only.** No 32-bit or ARM64 variants.

## The platform boundary

```
 main.c / render.c / input.c / layout.c / buffer.c / selection.c / config.c
 terminal.c (shared reader pipeline + screen callbacks)
        │
        │  ptx_* toolkit calls           PtxPty session calls
        ▼                                 ▼
 ┌──────────────────────┐      ┌──────────────────────────────────────┐
 │ src/shim.c           │      │ POSIX: src/pty_posix.c (forkpty)     │
 │ SDL3 window/scenes   │      │ Windows: ms-windows/src/pty_conpty.c │
 │ + selected text      │      │          ConPTY + Windows PowerShell │
 │ backend (DirectWrite)│      │                                      │
 └──────────────────────┘      └──────────────────────────────────────┘
        ▲                                 ▲
        └──────── Windows-only glue: ms-windows/src/entry.c ───────────┘
```

`src/shim.c` and the selected text backend files (`macos/src/text_coretext.c`,
`ms-windows/src/text_dwrite.c`, `src/text_stbtt.c`, `src/text_sdlttf.c`) are
the only files that include SDL3 headers; `src/text_sdlttf.c` is the only file
that names SDL3_ttf, and `ms-windows/src/text_dwrite.c` is the only file that
names DirectWrite. Likewise, `ms-windows/src/` is the only place that names
Win32 APIs.

## Session abstraction: `PtxPty`

Today `TerminalApp` stores a POSIX file descriptor and a `pid_t`
(`src/app.h`), `terminal.c` calls `forkpty`, and `layout.c` calls
`ptx_io_set_winsize(app->pty_master, ...)`. That leaks POSIX details into
shared code.

The port introduces an opaque `PtxPty` session (sketch; exact names can be
adjusted during implementation):

```c
typedef struct PtxPty PtxPty;

typedef enum {
    PTX_PTY_READ_DATA,
    PTX_PTY_READ_AGAIN,
    PTX_PTY_READ_EOF,
    PTX_PTY_READ_ERROR
} PtxPtyReadResult;

PtxPty *ptx_pty_spawn(int rows, int cols, PtxError **error);
PtxPtyReadResult ptx_pty_read(PtxPty *pty, size_t max,
                              void **bytes, PtxError **error);
size_t ptx_pty_write(PtxPty *pty, const void *data, size_t len);
bool ptx_pty_resize(PtxPty *pty, int rows, int cols,
                    int width_px, int height_px);
void ptx_pty_shutdown(PtxPty *pty);   /* unblock I/O, stop the child */
void ptx_pty_free(PtxPty *pty);       /* release handles and memory */
```

| Operation | POSIX backend | Windows backend |
| --- | --- | --- |
| `spawn` | `forkpty`, `exec` login shell, non-blocking master fd. | ConPTY session running Windows PowerShell; see [conpty.md](conpty.md). |
| `read` | Non-blocking `read`; `AGAIN` when no data, `EOF` on close. | Blocking `ReadFile` on the ConPTY output pipe; `DATA` or `EOF`/`ERROR`. |
| `write` | Write all bytes to the master fd, tolerating `EAGAIN`. | Enqueue bytes for the dedicated writer thread; never block the UI thread. |
| `resize` | `ioctl(TIOCSWINSZ)`. | `ResizePseudoConsole(hpc, COORD{cols, rows})`. |
| `shutdown` | Close fd, kill/reap the child, unblock the reader. | `ClosePseudoConsole` while the reader keeps draining; join writer; wait/terminate child. |
| `free` | Release the struct. | Close remaining handles, free queues/locks/struct. |

`TerminalApp` changes from `int pty_master; pid_t shell_pid;` to
`PtxPty *pty;` and keeps `PtxThread *read_thread`. The POSIX serial path can
wrap its fd in the same channel shape so `terminal.c` still has one reader
path; Windows serial is deferred.

### Shared reader pipeline stays intact

`terminal.c` keeps the three stages exactly as documented in
`docs/rendering/architecture.md`:

1. `ptx_pty_read()` returns a chunk (`DATA`), nothing yet (`AGAIN`), or EOF.
2. `ptx_scp_rewrite()` normalises the stream and reports `?2026` signals.
3. Under `vterm_lock`, `vterm_input_write()` parses it into libvterm.

The reader still marks `app->dirty` after each chunk, and all libvterm access
still runs under `vterm_lock`. Two differences are required by Windows:

- **`AGAIN` vs `EOF` are distinct.** POSIX previously treated both as `NULL`
  and slept 4 ms. On Windows a blocking `ReadFile` returns EOF when the shell
  exits; the reader must exit instead of spinning. POSIX should map `EAGAIN`
  to `AGAIN` and a closed fd/zero read to `EOF`.
- **Writes may be queued.** `terminal_write()` still logs traffic counters and
  calls `ptx_pty_write()`, but on Windows that enqueues bytes for the writer
  thread rather than performing a blocking pipe write on the main thread.

### Threads

| Thread | Where | Responsibility |
| --- | --- | --- |
| Main | `main()` / SDL event loop | Window, input, layout, rendering, dirty-bit consumption, `ResizePseudoConsole`. |
| `PTY_Reader` | `terminal.c` | Read from `PtxPty`, normalise, parse under `vterm_lock`, mark dirty. On Windows it blocks in `ReadFile`. |
| `PTY_Writer` | Windows backend only | Drain the input queue with blocking `WriteFile` calls; keeps the main thread non-blocking. |
| ConPTY internals | Windows | Console host translation between PowerShell/console APIs and the VT byte stream. |

Only the reader mutates terminal state and only the main thread draws, as
before. The writer thread only touches the input queue and the input pipe.

### Shutdown order

`terminal_free()` needs a two-step teardown because the reader may be blocked
in a read and the writer may be blocked in a write:

1. `ptx_pty_shutdown(pty)` stops accepting input, closes the ConPTY session
   while the reader is still draining, wakes/cancels the writer, and waits for
   or terminates the child. (POSIX: close fd, kill/reap child.)
2. Join `app->read_thread`; the reader sees EOF/error and exits.
3. `ptx_pty_free(pty)` closes the remaining handles and frees the session.

The Windows details and the Windows 11 24H2 `ClosePseudoConsole` behavior are
in [conpty.md](conpty.md).

## Process entry point

`ptx` is a GUI terminal emulator, but it also has a CLI (`--help`,
`--config`, and on POSIX `--serial`). On Windows:

- The executable uses `/SUBSYSTEM:WINDOWS`, so launching `ptx.exe` from
  Explorer does not open a second console window.
- `ms-windows/src/entry.c` provides `wWinMain`. It calls
  `AttachConsole(ATTACH_PARENT_PROCESS)`; if that succeeds, it reopens
  `stdout`/`stderr` on `CONOUT$` so CLI output and `ptx_warning()` messages are
  visible when launched from `cmd.exe` or PowerShell.
- `CommandLineToArgvW(GetCommandLineW(), ...)` is converted from UTF-16 to
  UTF-8 and passed to a platform-neutral `ptx_main(int argc, char **argv)`.
  The existing `main()` in `src/main.c` becomes a thin POSIX wrapper around
  `ptx_main`, or is guarded by `#ifndef _WIN32`.
- SDL3's `SDL_main.h` entry-point magic is not used: ptx owns the entry point
  and SDL3 does not require a special entry function.
- Test executables stay `/SUBSYSTEM:CONSOLE` with a normal `main()`, so
  `scripts/test.ps1` can run them and inspect exit codes and output.

Internal strings and paths stay UTF-8 everywhere, matching the POSIX code.
Win32 calls convert at the boundary with `MultiByteToWideChar` /
`WideCharToMultiByte`; file opens use `_wfopen` so non-ASCII user names and
paths work.

## Windows system integration

### Configuration

`src/config.c` is mostly portable but uses `getline`, `fmemopen`, `strdup`,
`strndup`, `HOME`, `XDG_CONFIG_HOME`, and `/etc/ptx/config`. Windows changes:

| Concern | Windows behavior |
| --- | --- |
| Discovery order | System-wide `%ProgramData%\ptx\config` is read first as a base. The user layer is `--config PATH` (replaces discovery), else `%PTX_CONFIG%`, else `%APPDATA%\ptx\config`; user values override the system file. |
| `~` expansion | Expand leading `~/` or `~\` using `%USERPROFILE%`. |
| Known folders | `%APPDATA%` / `%ProgramData%` are resolved through the Win32 wide environment API (known-folder lookup can be added later); fallback semantics stay the same. |
| Paths | UTF-8 internally; open files through a `ptx_fopen_utf8()` wrapper that converts to UTF-16 and calls `_wfopen`. |
| Parser helpers | Replace `getline`/`fmemopen` with a small portable line reader over `FILE *` and memory strings; add portable `ptx_strdup`/`ptx_strndup`. `fmemopen` is only needed by `ptx_config_parse_string()` tests. |
| Config format | Unchanged git-config grammar and keys. `[serial]` keys still parse; they are simply unused on Windows v1. |

### Fonts

`load_font()` in `src/main.c` currently hardcodes Linux/macOS paths. Move font
candidate selection behind a small platform helper so `test_blink` and the app
share it. On Windows, resolve `%WINDIR%` (via `GetWindowsDirectoryW`) and try,
in order:

1. `%WINDIR%\Fonts\CascadiaMono.ttf` (if present)
2. `%WINDIR%\Fonts\consola.ttf` (Consolas, inbox on Windows 11)
3. `%WINDIR%\Fonts\cour.ttf` (Courier New fallback)

The DirectWrite backend converts UTF-8 paths to UTF-16 with
`MultiByteToWideChar` (`ptx_win32_utf8_to_utf16`), loads the face with
`IDWriteFactory::CreateFontFileReference` / `CreateFontFace`, derives cell
metrics from `IDWriteFontFace::GetMetrics` and advances from
`GetDesignGlyphMetrics`, and rasterizes glyph runs with
`IDWriteFactory2::CreateGlyphRunAnalysis` / `CreateAlphaTexture` into an
alpha coverage bitmap. SDL3 uploads that bitmap as a texture and composites
it with `SDL_RenderTexture`; SDL3_ttf (optional fallback) also accepts UTF-8
paths on Windows. Box-drawing and braille are still drawn as geometry by
`boxdraw.c`, so the font choice only affects ordinary text.

### Clipboard and newlines

Windows `CF_UNICODETEXT` uses CRLF line endings. `src/selection.c` currently
normalises pasted text with:

```c
case PTX_PASTE_CR:
    copy[out++] = (c == '\n') ? '\r' : c;
```

For CRLF input that produces `\r\r` (two Enters) — a real bug on Windows
clipboards. The port must normalise CRLF as one line break:

- `PTX_PASTE_CR` (default): `\r\n`, lone `\r`, and lone `\n` each become one
  `\r`.
- `PTX_PASTE_LF`: drop `\r`, keep `\n`.
- `PTX_PASTE_AS_IS`: unchanged.

On the copy side, `ptx_clipboard_set_content()` on Windows should place CRLF
on `CF_UNICODETEXT` (normalising lone `\n` to `\r\n`) if SDL3 does not already
do so; verify with a clipboard round-trip test. Primary selection is
Linux-specific; on Windows the secondary clipboard calls can fail harmlessly
because `copy_selection()` also writes the default clipboard.

### Input, IME, and DPI

- SDL3 delivers typed text (including IME results) as UTF-8 through
  `SDL_EVENT_TEXT_INPUT`; `PTX_EVENT_TEXT` already carries UTF-8. Verify IME
  composition and text longer than `PtxEvent.text[32]` (currently truncated).
- Key mapping in `src/input.c` and `src/shim.c` is portable. Windows-specific
  behavior to verify:
  - AltGr arrives as Ctrl+Alt; make sure `handle_key()` does not emit a
    control character before the text event for layouts that use AltGr.
  - `Ctrl+Shift+C` / `Ctrl+Shift+V` already work. Consider also `Ctrl+V` for
    paste on Windows (Windows Terminal convention) as a follow-up; `Ctrl+C` is
    still the interrupt character.
  - Shift+Right-click opens ptx's context menu, unchanged.
- SDL3 handles Windows DPI awareness. Window coordinates and font metrics stay
  in logical pixels like other SDL platforms; check crispness at 100%, 150%,
  and 200% scaling before changing `FONT_SIZE` or layout math.

### Serial

`src/serial.c` is built on POSIX `termios` and is excluded from the Windows
project in v1. `main.c` should reject `--serial` / `--serial-info` on Windows
with a clear "serial is not supported on Windows yet" message and a non-zero
exit code. A later phase can implement a Win32 `DCB` backend behind the same
channel/reader contract; nothing in the renderer or buffer needs to change.
