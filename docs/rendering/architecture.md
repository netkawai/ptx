# Architecture: from bytes to pixels

ptx is a terminal emulator. A program (a shell, `opencode`, `nvim`, ...) writes
bytes to a pseudo-terminal (PTY); ptx turns them into cells and draws the cells.
This document describes the shape of that pipeline and the threads that run it.

For the decision record and a single history table, see
`sessions/memory/2026-12-19-terminal-rendering-and-cursor.md`.

## The layers

```
   program (shell / TUI)
          │  bytes on a PTY
          ▼
 ┌──────────────────────────┐  reader thread
 │ PTY reader               │  src/terminal.c
 │  read → normalise → parse│  src/scp.c (normalise)
 └──────────────────────────┘
          │  libvterm parses; calls ptx back
          ▼
 ┌──────────────────────────┐
 │ libvterm (vendored)      │  libvterm/
 │  VT parser + screen state│
 └──────────────────────────┘
          │  screen callbacks (damage, movecursor, sb_pushline, settermprop …)
          ▼
 ┌──────────────────────────┐
 │ ptx terminal state       │  src/buffer.c, src/cell.c
 │  scrollback ring         │
 │  viewport model          │
 │  flags (cursor_visible…) │
 └──────────────────────────┘
          │  app_mark_dirty → dirty bit
          ▼
 ┌──────────────────────────┐  main thread
 │ frame builder            │  src/render.c
 │  combined_get_cell()     │
 │  append shapes + text    │
 └──────────────────────────┘
          │  PtxScene (recorded draw commands)
          ▼
 ┌──────────────────────────┐
 │ toolkit / backend        │  src/ptx.h + src/shim.c (SDL3)
 │  present frame           │
 └──────────────────────────┘
```

Two rules hold the design together:

1. **libvterm is the single source of truth for the screen.** ptx never
   re-implements VT parsing. It reads cells *out* of libvterm and keeps only the
   extra state libvterm does not (a scrollback ring it owns, cursor visibility,
   presentation flags).
2. **Only the reader thread mutates terminal state; only the main thread draws.**
   The two communicate through a dirty bit (and a mutex around libvterm).

## The threads

| Thread | Starts in | Does | Owns |
| --- | --- | --- | --- |
| Main | `main()` | event loop; builds and presents frames | the window, the scene, rendering |
| Reader | `terminal_start_reader()` | reads the PTY, normalises, parses via libvterm | the PTY fd, the normaliser |

All libvterm access is serialised on `app->vterm_lock` because libvterm is not
thread-safe:

- the reader holds it while calling `vterm_input_write()`;
- the renderer holds it while reading cells (`combined_get_cell`) and the
  cursor position (`draw_cursor`).

Callbacks fired *from inside* `vterm_input_write()` (on the reader thread) must
not take `vterm_lock` again; they already run under it, so they only touch ptx
state (the scrollback ring, atomic flags).

## The dirty model

- `app_mark_dirty(app)` sets `app->dirty = 1` (an atomic int). Safe from any
  thread.
- `app_take_dirty(app)` atomically clears it and reports whether it was set.
  Main thread only.

Anything that changes what should be on screen calls `app_mark_dirty`:

- the reader, after parsing a chunk (`src/terminal.c`);
- libvterm's `damage` / `moverect` / `movecursor` / `resize` callbacks;
- the main loop's input handling (keys, mouse, resize, scroll, menu);
- the **blink timer** (`blink_tick()` in `src/main.c`).

The main loop draws a frame whenever `app_take_dirty()` is true:

```c
while (app.running) {
    ptx_main_context_iteration(app.main_context, true, 4);
    ptx_application_set_presentation_paused(app.application, /* ?2026 … */);
    if (app_take_dirty(&app))
        render_terminal_cells(&app);
}
```

That is the whole contract: *mark dirty when the picture should change; draw
once per dirty bit.* Everything else in this folder is detail underneath it.

## Where each concern lives

| Concern | Files |
| --- | --- |
| PTY spawn, reader thread, stream normaliser hand-off | `src/terminal.c` |
| SCP / `?2026` stream normalisation | `src/scp.c`, `src/scp.h` |
| Scrollback ring, viewport (adjustment), combined cell fetch | `src/buffer.c`, `src/buffer.h` |
| libvterm cell → compact `SbCell` | `src/cell.c`, `src/cell.h` |
| Frame building | `src/render.c`, `src/render.h` |
| Box-drawing / block / braille geometry | `src/boxdraw.c`, `src/boxdraw.h` |
| Toolkit types and snapshot/text API | `src/ptx*.h` |
| SDL3 backend | `src/shim.c` |
| Main loop, events, layout, blink timer | `src/main.c` |

## Startup sequence (why the order matters)

`main()` builds things in a specific order; a few steps are load-bearing:

1. `vterm_new(rows, cols)` then `vterm_screen_enable_altscreen(vts, 1)` **before**
   `vterm_screen_reset`. The alternate buffer is sized from the construction
   size, so it must exist before the first resize, or full-screen programs leave
   content behind on quit.
2. `buffer_init()` creates the viewport adjustment; `layout_init()` creates the
   scrollbar that visualises it.
3. `terminal_spawn()` forks the shell and starts the reader thread.
4. `recompute_layout()` sets the grid size from the window and the font metrics.
5. The main loop starts; the blink timer is registered on the main context.

See [cells-and-scrollback.md](cells-and-scrollback.md) for the viewport and
[events-and-frames.md](events-and-frames.md) for the loop.

## History of the layers

- **`64e1a6a` — Scrollback.** libvterm only holds the visible screen, so ptx
  grew its own ring for history beyond it (see
  [cells-and-scrollback.md](cells-and-scrollback.md)).
- **`3696240` — Vendored libvterm + UTF-8 mode.** libvterm was added as a shared
  library and set to UTF-8; before that, non-ASCII bytes were decoded through the
  94-character GL charset and box glyphs came out as stray `b`s.
- **`a970997` — Toolkit layer.** Every SDL3 call was moved behind the
  GTK4/GLib-shaped `src/ptx*.h` API, and `src/shim.c` became the only file that
  includes the vendor headers. This is why `render.c` talks about scenes and
  layouts rather than `SDL_Renderer`.
- **`47277b5` — Alternate screen + `EXPOSE`.** `vterm_screen_enable_altscreen()`
  was moved *before* the screen reset (step 1 above) because full-screen programs
  otherwise left content behind on quit; and `PTX_EVENT_EXPOSE` was added because
  SDL's back buffer is undefined after expose/resize.
- **Dec 2026 — presentation pipeline.** `?2026` introduced a presentation gate in
  the main loop (`ptx_application_set_presentation_paused`); it defers only the
  present, never parsing.
