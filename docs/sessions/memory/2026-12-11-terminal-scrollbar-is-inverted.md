---
title: "Terminal scrollbar: invert the range so the tick rests at the bottom"
date: 2026-12-11T00:00:00
category: terminal-rendering
related: [tech-other]
sources: [N]
original_query: "for scrollbar, behavior is opposite of traditional one, scroll bar appears top, and then to scroll up I need drag down"
---

# Invert the terminal scrollbar

## Problem

The viewport adjustment counts lines scrolled **up** from the live screen:
`value = 0` is the live screen and `value = upper - page_size` is the oldest
history. The scrollbar rendered this directly, non-inverted, so `value 0`
sat at the **top** of the trough and the highest value at the bottom. That
is backwards for a terminal: the live view should be a tick at the bottom,
and dragging up should reveal older lines.

## Cause

`PtxRange` hard-coded a non-inverted layout:

- `slider_fractions()` divided by `upper - lower` instead of the distance the
  slider can travel, `upper - lower - page_size` (GtkRange uses the latter),
  and ignored `PtxRange.inverted` entirely.
- `ptx_scrollbar_drag()` always moved the value with the pointer delta.
- Trough clicks decided direction by comparing the pointer to the slider's
  pixel position.

## Decision

Use the GTK-native mechanism: `ptx_range_set_inverted(range, TRUE)` on the
terminal scrollbar (`src/layout.c`). With the value convention above, an
inverted range pins `value 0` to the bottom of the trough.

Make the range honour inversion the way `GtkRange` does (`gtk/gtk/gtkrange.c`):

- Geometry: `y = (trough - height) * ((value - lower) / (upper - lower - page_size))`,
  then `y = trough - y - height` when inverted.
- Drag: negate the pointer delta when inverted.
- Trough click: convert the pointer coordinate to a value with the GTK
  `coord_to_value()` formula (inversion applied), then page forward when that
  value is greater than the current one. This is equivalent to comparing the
  pointer against the slider only for non-inverted ranges.

## Verification

`tests/test_widgets.c` asserts, for an inverted range:

- `value 0` puts the slider flush with the bottom of the trough;
- the highest reachable value puts it flush with the top;
- dragging up increases the value, dragging down decreases it, clamped at
  the ends;
- trough clicks page by the value under the pointer, not by pixel side.

## Files

- `src/range.c` — inversion-aware slider geometry over `upper - lower - page_size`
- `src/scrollbar.c` — inversion-aware drag and trough click
- `src/layout.c` — mark the terminal scrollbar inverted
- `src/range.h` — document inversion
- `tests/test_widgets.c` — inverted-range coverage
