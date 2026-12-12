---
title: "Clear leftover screens on TUI quit and after window resize"
date: 2026-12-11T00:00:00
category: terminal-rendering
related: [tech-other]
sources: [N]
original_query: "when I quit opencode or resize window, not whole screens are cleared out, some garbge text left over"
---

# Clear leftover screens on TUI quit and resize

## Problem

Two visible leftovers, both of which present as "garbage text stuck on
screen":

1. **After a full-screen TUI (opencode, vim, less) quits**, part of its
   layout stays behind.
2. **After the window is resized, unminimised, restored, or moved between
   displays**, stale glyphs survive.

## Causes

### 1. The alternate screen was never allocated

libvterm only keeps a separate alternate screen when told to. ptx never
called `vterm_screen_enable_altscreen()`, so:

- `SM/RM 1049` (`\x1b[?1049h/l`) did *not* switch buffers. Enter only erased
  the primary screen (`libvterm/src/state.c`, `VTERM_PROP_ALTSCREEN`).
- Leaving the alternate screen therefore restored nothing, and whatever the
  TUI had drawn could remain.

A standalone libvterm probe shows the difference directly:

| after `\x1b[?1049h` … paint … `\x1b[?1049l` | row 0 col 0 |
| --- | --- |
| without `enable_altscreen` | `T` (TUI content survives) |
| with `enable_altscreen`    | `P` (primary `PROMPT$` restored) |

### 2. Expose / restore never forced a repaint

`translate_event()` ignored `SDL_EVENT_WINDOW_EXPOSED`, `*_RESTORED`,
`*_SHOWN` and `*_DISPLAY_CHANGED`. The window-system backbuffer is undefined
after each of those, so SDL presented stale pixels. The app only redrew when
`app_take_dirty()` was set, which nothing set on expose.

## Decision

- Call `vterm_screen_enable_altscreen(app.vts, 1)` in `main.c` before
  `vterm_screen_reset()`. The alt buffer is sized from the terminal's
  construction size, so it must exist before the first resize.
- Add `PTX_EVENT_EXPOSE` (a ptx extension; GTK4 has no expose event, it
  schedules a frame with `gdk_surface_queue_render()` and repaints through
  `GtkWidget::draw`). `shim.c` maps SDL's expose/shown/restored/display-changed
  events to it, and `main.c` calls `app_mark_dirty()`.

## Verification

- `scripts/diagnostics/alt-screen/alt_probe.c` proves the primary screen is
  restored with the enable call and is not without it.
- `./build-ptx.sh`, `ctest` and `scripts/diagnostics/smoke-run.sh` pass.

## Files

- `src/main.c` — enable alt screen; handle `PTX_EVENT_EXPOSE`
- `src/ptx_types.h` — `PTX_EVENT_EXPOSE`
- `src/shim.c` — translate expose/restore events
- `scripts/diagnostics/alt-screen/alt_probe.c` — regression probe
