# AGENTS.md

Project guidance for agents working in this repository.

## What this is

`ptx` is a small terminal emulator written in C11. It uses **libvterm** for
VT/ANSI parsing and **SDL3 + SDL3_ttf** for rendering and input. It targets
Linux (including Wayland) and macOS.

## Build and run

```sh
./build-ptx.sh          # wraps CMake; produces build/ptx
./build/ptx             # smoke test
```

Dependencies are resolved through CMake config packages, falling back to
pkg-config: **SDL3** and **SDL3_ttf**. **libvterm** is vendored under
`libvterm/` (MIT) and built as a shared library. A plain CMake build works
too:

```sh
cmake -S . -B build && cmake --build build -j
```

## Layout

| Area | Files |
| --- | --- |
| Entry point / main loop | `src/main.c` |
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
