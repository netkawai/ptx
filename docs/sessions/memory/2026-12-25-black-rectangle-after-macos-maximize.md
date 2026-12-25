---
title: "Black rectangle after macOS zoom/maximize is reflowed scrollback with zeroed colors"
date: 2026-12-25T00:00:00
category: terminal-rendering
related: [tech-other]
sources: [N]
original_query: "double click title bar on macOS leaves the original-size top-left rectangle black after running ls -la"
---

# Black rectangle after macOS zoom/maximize

## Symptom

Launch `ptx.app` (macOS), run `ls -la` in the shell, then double-click the
title bar to zoom/fill the window. The original-size area in the top-left
turned into a solid black rectangle instead of the theme background
(`#1e1e1e`). A plain shell prompt without enough output to create scrollback
did not reproduce it.

## Root cause

`ls -la` in the home directory produces 61 lines, so the terminal scrollback
contains lines above the initial 24-row screen. Enlarging the window makes
libvterm reflow the screen and call the `sb_popline` callback to pull
scrollback lines back into the new rows.

ptx's `buffer_pop_line()` zero-initialized each reconstructed
`VTermScreenCell`:

```c
memset(cells, 0, (size_t)cols * sizeof(VTermScreenCell));
```

A zeroed `VTermColor` is **RGB black** (`type == VTERM_COLOR_RGB == 0`), not
the default foreground/background sentinel (`VTERM_COLOR_DEFAULT_FG` /
`VTERM_COLOR_DEFAULT_BG`). For cells with no explicit colour, the later
`if (s->flags & F_FG/F_BG)` branches did nothing, leaving the zeroed RGB
black values in place. `cell_from_screen()` then saw non-default colours and
set `F_FG`/`F_BG` to black, so `draw_cells()` painted opaque black cell
rectangles and black text over the reflowed rows.

That is why the black region was exactly the reflowed scrollback geometry
(80 old columns × 20 new rows = 800×380 px at the 10×19 SF Mono cell), while
the rest of the enlarged window showed the normal clear colour. It was a
scrollback-reflow colour bug, not an SDL renderer/back-buffer redraw bug.

## Fix

In `buffer_pop_line()`, mark every cell's `fg`/`bg` as default before copying
scrollback data:

```c
for (int i = 0; i < cols; i++) {
    cells[i].fg.type = VTERM_COLOR_DEFAULT_FG;
    cells[i].bg.type = VTERM_COLOR_DEFAULT_BG;
}
```

Cells with explicit `F_FG`/`F_BG` still overwrite these with
`vterm_color_rgb()` in the existing loop.

## Regression test

`tests/test_buffer.c` (CTest `buffer`):

- pushes plain default-colour lines into scrollback,
- pops one line with `buffer_pop_line()`,
- asserts every cell is marked default fg/bg,
- asserts `cell_from_screen()` sets neither `F_FG` nor `F_BG`,
- asserts text cells were preserved.

## Verification

- `./build-ptx.sh` builds cleanly and rebuilds `build/ptx.app`.
- `ctest --test-dir build --output-on-failure`: **11/11 pass**, including
  `buffer`.

## Files

- `src/buffer.c` — initialize default fg/bg in `buffer_pop_line()`
- `tests/test_buffer.c` — regression test
- `CMakeLists.txt` — `test_buffer` target
