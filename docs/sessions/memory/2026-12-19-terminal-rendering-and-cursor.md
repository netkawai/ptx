---
title: "Terminal rendering and cursor architecture, with its code history"
date: 2026-12-19T00:00:00
category: terminal-rendering
related: [tech-other]
sources: [N]
original_query: "write to memory, those terminal rendering and cursor handling, update code as well document together"
---

# Terminal rendering and cursor architecture

This is the durable record of how ptx turns terminal bytes into pixels and how the
text cursor is drawn. It is the index for the layer-by-layer reference in
`docs/rendering/` and records the decisions and the fixes that produced the
current shape. The vendored libvterm stays byte-for-byte upstream; ptx owns only
the scrollback, the viewport, the cursor policy, and the stream normaliser.

## The pipeline, in one view

```
program ─► PTY ─► reader thread: read → normalise (src/scp.c) → vterm_input_write
                       │
                       ▼  libvterm screen callbacks (damage, movecursor,
                       │  settermprop, sb_pushline/popline/clear, resize)
                  ptx state: scrollback ring (src/buffer.c), cursor_visible,
                       │      sync_active            (flags, atomics)
                       ▼  app_mark_dirty
   main thread: loop → render_terminal_cells (src/render.c)
                       │  ptx_renderer_begin → clear → draw_cells →
                       │  scrollbar → draw_cursor → menu → ptx_renderer_end
                       ▼  PtxScene (recorded shapes/text) → shim.c → SDL3 present
```

Two invariants:

1. **libvterm is the single source of truth for the screen.** ptx reads cells out
   of it; it only keeps state libvterm does not.
2. **Only the reader thread mutates terminal state; only the main thread draws.**
   They communicate through a dirty bit, and every libvterm access is serialised
   on `vterm_lock` (libvterm is not thread-safe).

## Decisions this architecture depends on

- **Render on dirty, full repaint.** `render_terminal_cells()` redraws the whole
  window when `app_take_dirty()` is true; libvterm's damage rectangles are
  available but ignored. This is trivial to reason about and correct after
  expose/resize, where the back buffer is undefined.
- **Cursor is one extra shape, drawn near-last**, gated by DECTCEM, the live
  viewport, and the blink phase. See `docs/rendering/cursor.md`.
- **The blink is a timer, never a side effect of drawing.** Rendering must never
  be what schedules the next blink.
- **Stream normalisation lives in one module** (`src/scp.c`): it rewrites a bare
  `ESC[s`/`ESC[u` to DECSC/DECRC and reports `?2026` toggles, so libvterm only
  sees a dialect it parses correctly.
- **`?2026` defers presentation only.** Parsing and state keep advancing; the
  main loop holds the present via `ptx_application_set_presentation_paused()`.

## Cursor handling, condensed

| Aspect | Owner | Rule |
| --- | --- | --- |
| Position | libvterm | live screen only; no cursor when scrolled back |
| Visibility (DECTCEM `?25h/l`) | libvterm → `app->cursor_visible` | hidden ⇒ not drawn |
| Blink phase | `cursor_blink_on()` (clock) | 500 ms; on by default for a visible cursor |
| Blink scheduling | `blink_tick()` timer in `main.c` | marks dirty every 500 ms while a cursor could show |
| Drawing | `draw_cursor()` in `render.c` | 55% white box over the cell |

## Code-change history (why the rules exist)

| Commit / date | Change | Bug it fixed |
| --- | --- | --- |
| `64e1a6a` | scrollback ring + combined buffer + selection | history beyond libvterm's screen |
| `b195177` | GTK-like scrollbar semantics, inverted range | paged/dragged the wrong way |
| `db47ca7` | box-drawing/block/braille drawn as geometry | `opencode` showed `□`, detached strokes, missing double-line set |
| `3696240` | vendored libvterm, UTF-8 mode | non-ASCII decoded via 94-char GL set → stray `b` |
| `a970997` | GTK4/GLib-shaped toolkit layer; `shim.c` only backend | keep the backend swappable |
| `47277b5` | alt screen enabled before reset; `PTX_EVENT_EXPOSE`; inverted scrollbar | TUI quit/resize left stale pixels |
| `39b6b7f` | positive slider width | UI-layer split regressed scrollbar to zero width |
| `6c0a587` (2026-12-19) | DECTCEM mirrored; `src/scp.c` normaliser; `?2026` presentation pause; blink moved to a timer | cursor hidden/flickering; prompt overwrote scrollback after quit; idle cursor froze in plain bash |

The 2026-12-19 work is detailed in
`2026-12-19-cursor-visibility-and-csi-s.md` (three findings: DECTCEM ignored,
bare `CSI s` homes the cursor, blink self-scheduled from a render).

## Tests and diagnostics that pin the behaviour

- `tests/test_cursor.c` — DECTCEM tracking, bare `ESC[s` save (no homing), and
  `?2026` reporting, over a real PTY + reader thread.
- `tests/test_blink.c` — the blink phase flips with time; a render does not
  re-arm the blink (the idle-freeze guard).
- `tests/test_scrollbar.c`, `tests/test_boxdraw.c` — scrollbar paints/anchors;
  box geometry.
- `scripts/diagnostics/cursor-alt/` — capture real streams from `opencode`/`nvim`
  and replay through libvterm and the real renderer; `shellloop_probe.c` runs a
  real shell through the real main loop to sample the cursor over time.
- `scripts/diagnostics/scrollbar/`, `scripts/diagnostics/alt-screen/`.

## References

- `docs/rendering/` — README, architecture, cells-and-scrollback,
  render-pipeline, cursor, events-and-frames (the layer-by-layer reference).
- `docs/escape-sequences.md` — each sequence with its standard source and real
  usage, plus byte/hex layouts.
