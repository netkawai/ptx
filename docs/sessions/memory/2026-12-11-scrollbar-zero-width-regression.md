---
title: "Vertical scrollbar rendered zero-width and was invisible"
date: 2026-12-11T00:00:00
category: terminal-rendering
related: [tech-other]
sources: [N]
original_query: "after change it, vertical scroll visible anymore, use kind of screen capture to check and write test more and verify that bug"
---

# Vertical scrollbar was invisible (zero-width slider)

## Problem

After the UI-layer split the vertical scrollbar stopped showing on screen.

## Cause

`ptx_scrollbar_render()` called

```c
ptx_range_slider_geometry(&self->range, 0.0f, &trough, &slider)
```

with a **spread of 0**. `ptx_range_slider_geometry()` builds the slider rect
as `PTX_RECT_INIT(short_start, pos, spread, len)`, so the slider came back
zero pixels wide; the pill was then filled with `sw = 0` and painted
nothing. The `ptx_scrollbar_get_slider()` call just before it *did* use the
real `THUMB_WIDTH`, but the second geometry call overwrote that slider with
the zero-width one.

This was a regression from `a970997` ("Add GTK4/GLib-shaped UI abstraction
layer"): the pre-refactor code (`b195177`) passed
`spread = active ? THUMB_WIDTH_HOVER : THUMB_WIDTH` and centred the pill in
the gutter.

## Decision

- Pass the real `spread` (`THUMB_WIDTH` idle, `THUMB_WIDTH_HOVER` active) to
  the geometry call in `ptx_scrollbar_render()`.
- Centre both the trough and the slider in the gutter. Geometry places them
  at the allocation's left edge (`short_start`); render shifts by `cx`.
- Coverage:
  - `tests/test_scrollbar.c` (new `ctest` target `scrollbar`) renders into a
    CPU scene and asserts the slider paints pixels, is bottom-anchored at
    `value 0`, top-anchored at the maximum, moves with the value, and is
    absent when the page covers the range. Reverting the fix makes
    `test_slider_paints` fail.
  - `scripts/diagnostics/scrollbar/` captures real frames to BMP/PNG
    (`run.sh`) and has a pixel probe (`run.sh --check`).

## Verification

A rendered-frame capture (CPU scene -> BMP/PNG, side by side) confirmed the
pill sits at the bottom of the gutter on the live screen and at the top when
scrolled into history. `ctest` includes the new pixel test; the original bug
reproduces as a failure of `test_slider_paints`.

## Files

- `src/scrollbar.c` — pass `spread`, centre trough and slider
- `tests/test_scrollbar.c`, `CMakeLists.txt` — pixel render test
- `scripts/diagnostics/scrollbar/{capture.c,scrollbar_probe.c,run.sh}`
