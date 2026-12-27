# AGENTS.md

Project guidance for agents working in this repository.

## What this is

`ptx` is a small terminal emulator written in C11. It uses **libvterm** for
VT/ANSI parsing and **SDL3** for rendering and input. Text rendering uses
**native CoreText/CoreGraphics on macOS** (macOS 11.0+), **stb_truetype on
Linux** (vendored public-domain single header), and **native DirectWrite on
Windows**. **SDL3_ttf** remains an optional fallback on every platform.
It targets Linux (including Wayland), macOS, and Windows.

The SDL3 backend is hidden behind a small GLib/GTK4/libadwaita-shaped
abstraction layer (`src/ptx*.h` + `src/shim.c`); see "UI abstraction layer"
below and `docs/sessions/memory/2026-12-11-ui-abstraction-layer.md`.

## Build and run

```sh
./build-ptx.sh          # wraps CMake; produces build/ptx
./build/ptx             # smoke test
```

On macOS the build also creates `build/ptx.app` (`Contents/Info.plist` with
bundle ID `com.netkawai.ptx` and `Contents/MacOS/ptx`).

Dependencies are resolved through CMake config packages, falling back to
pkg-config. **SDL3** is required everywhere. The default text backends are
native **CoreText/CoreGraphics/CoreFoundation** on macOS, native **DirectWrite**
on Windows (`dwrite.lib`, no SDL3_ttf), and the vendored public-domain
**stb_truetype** header (`third_party/stb/stb_truetype.h`) on Linux.
**SDL3_ttf** is optional and selectable with
`-DPTX_TEXT_BACKEND=sdl3_ttf` for A/B testing or fallback (on Windows, enable
the `sdl3-ttf` vcpkg feature). The default macOS deployment target is 11.0.
**libvterm** is vendored under `libvterm/` (MIT) and built as a shared
library. A plain CMake build works too:

```sh
cmake -S . -B build && cmake --build build -j
```

## Layout

| Area | Files |
| --- | --- |
| Entry point / main loop | `src/main.c` |
| UI abstraction layer (GTK4/GLib semantics) | `src/ptx.h` (umbrella), `src/ptx_types.h`, `src/ptx_error.h`, `src/ptx_geometry.h`, `src/ptx_scene.h`, `src/ptx_text.h`, `src/ptx_core.h`, `src/ptx_io.h`, `src/ptx_input.h`, `src/ptx_draw.h` |
| SDL3 backend (window/renderer/scenes) | `src/shim.c` |
| Text backends | `src/text_backend.h`, `macos/src/text_coretext.c` (macOS native), `ms-windows/src/text_dwrite.c` (Windows native DirectWrite), `src/text_stbtt.c` (Linux default; vendored `third_party/stb/stb_truetype.h`), `src/text_sdlttf.c` (optional SDL3_ttf fallback) |
| macOS native backend | `macos/src/` |
| Windows native backend | `ms-windows/src/` (DirectWrite text backend in `text_dwrite.c`) |
| Widget layer (PtxAdjustment/Range/Scrollbar) | `src/adjustment.*`, `src/range.*`, `src/scrollbar.*`, `src/orientable.*`, `src/adwaita.h` |
| Shared types and tunables | `src/app.h` (`TerminalApp`, font/scrollback/menu constants) |
| PTY + libvterm wiring | `src/terminal.c`, `src/terminal.h` |
| Screen buffer and scrollback | `src/buffer.c`, `src/cell.c` |
| Rendering | `src/render.c` |
| Input and key mapping | `src/input.c` |
| Selection and clipboard | `src/selection.c` |
| Context menu overlay | `src/menu.c` |
| Layout / metrics | `src/layout.c` |
| String helpers | `src/strutil.c` |
| Build helpers | `scripts/`, `CMakeLists.txt` |
| Diagnostic & probe scripts | `scripts/diagnostics/` |
| Documentation & sessions | `docs/` (`docs/sessions/`, `docs/AGENTS.md`) |
| Vendored libvterm (MIT, own target) | `libvterm/` |

## Conventions

- C11 (`-Wall -Wextra`); do not introduce new warnings.
- 4-space indentation. Header guards use the `PTX_<NAME>_H` form.
- Public functions are prefixed by their module (`terminal_*`, `render_*`, ...).
- **libvterm is not thread-safe.** All access must be serialised on
  `app->vterm_lock`; the PTY reader thread and the render thread both touch it.
- Request a redraw with `app_mark_dirty(app)` instead of drawing directly.
- Scrollback cells use the compact `SbCell`, not a full `VTermScreenCell`.
- Prefer small, focused changes; keep platform-specific code guarded
  (`#ifdef __APPLE__`, `APPLE` in CMake).
- Do not edit `libvterm/`; it is upstream MIT code kept byte-for-byte in its
  own directory. Patches belong in ptx's own sources, or are documented in
  `libvterm/README.md` as a deliberate local change.

## UI abstraction layer

High-level ptx code (`main.c`, `render.c`, `terminal.c`, `layout.c`, `input.c`,
`menu.c`, `selection.c`, `buffer.c`, the widget headers, ...) must not name the
backend. Only the backend files (`src/shim.c`, `src/text_backend.h`,
`macos/src/text_coretext.c`, `ms-windows/src/text_dwrite.c`,
`src/text_stbtt.c`, `src/text_sdlttf.c`) and program tests may include backend
headers or call `SDL_*` / `TTF_*` / `stbtt_*` / CoreText/CoreGraphics /
DirectWrite APIs. On Windows, only `ms-windows/src/` may include `<windows.h>`
or call Win32/DirectWrite APIs; `ms-windows/src/text_dwrite.c` is the only
file that names DirectWrite.

- Every toolkit type mirrors the upstream one it will eventually be swapped
  for: `PtxError`=GError, `PtxMutex`=GMutex, `PtxThread`=GThread,
  `PtxClipboard`=GdkClipboard, `PtxScene`=GtkSnapshot/GskRenderNode,
  `PtxLayout`=PangoLayout, `PtxApplication`=GtkApplication/Window,
  `PtxMainContext`=GMainContext, `PtxRect`/`PtxColor`=graphene/GdkRGBA.
- Function names are `gtk_*`/`g_*`/`gdk_*` equivalents with a `ptx_` prefix and
  the same arguments/return values (see the per-function `Equivalent of:`
  lines). Keep that one-to-one mapping so the backend can be replaced by
  re-implementing `shim.c` against the real libraries.
- Drawing goes through the snapshot/scene API (`ptx_renderer_begin*`,
  `ptx_snapshot_append_*`, `ptx_renderer_end`), never a raw renderer call.
- If you need a new primitive, add it to a `ptx_*.h` header with an
  `Equivalent of:` note and implement it in `shim.c` (or the selected text
  backend for text/font APIs); do not poke the backend from app code.
- Function-like constants (`PtxModifierType`, `PtxEventType`, `PtxEvent`) are
  mirrored to GDK's tagged-union event model (`event->button.x`,
  `event->key.key`, `event->scroll.direction`, ...).

## Scripts location

- **All scripts must go inside the repository.**
- Never create temporary scripts or test probes in `/tmp` or outside the repository tree.
- Build, maintenance, or packaging scripts belong in `scripts/`.
- Diagnostic, repro, and investigative probe scripts belong in `scripts/diagnostics/` (or subdirectories under it, e.g. `scripts/diagnostics/boxdraw/`).

## Memory notes & session history

When we settle a design decision or document session outcomes, record it in `docs/sessions/`:

- Architectural & design decisions: `docs/sessions/memory/YYYY-MM-DD-short-slug.md`.
- Keep the existing frontmatter shape used by the other notes (title, date,
  category, related, sources, original_query).
- State the decision and the rationale, and link to the relevant files.
- Investigation transcripts and session archives belong under `docs/sessions/` (e.g. `docs/sessions/<topic>/`).
- Load memory and session history from `docs/` (`docs/sessions/memory/` and `docs/sessions/`). In OpenCode, nested instructions in `docs/AGENTS.md` are autoloaded as you inspect or explore `docs/`.
- Never include secrets, tokens, credentials, or personal chat/session links.

## Verification

- Build cleanly with `./build-ptx.sh`.
- Launch `build/ptx` and confirm the shell works, resize behaves, scrollback and
  copy/paste still function.

## Do not commit

- Secrets of any kind: API keys, tokens, `.env` files, credentials.
- Generated build output (`build/`).
