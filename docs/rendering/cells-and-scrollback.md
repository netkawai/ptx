# Cells, scrollback, and the viewport

The renderer draws *cells*, not a byte stream. This document explains the cell
model, how history is kept, and how the visible rectangle is chosen from what can
be a very long buffer.

## The cell: `SbCell`

`src/app.h` defines the unit of terminal content:

```c
typedef struct {
    uint32_t chars[VTERM_MAX_CHARS_PER_CELL]; /* codepoints, NUL-terminated */
    uint8_t  width;   /* 1 = normal, 2 = wide (CJK), 0 = continuation */
    uint8_t  flags;   /* F_FG | F_BG | F_BOLD | F_UNDERLINE | F_REVERSE */
    uint8_t  fg_r, fg_g, fg_b;
    uint8_t  bg_r, bg_g, bg_b;
} SbCell;
```

Why not keep libvterm's `VTermScreenCell`? It is about 56 bytes; a 5000-line
scrollback at 80 columns would cost tens of megabytes. `SbCell` keeps only what
the renderer needs — the codepoints, the width, and resolved RGB.

Key points:

- **`chars` is a codepoint array, not bytes.** A cell can hold a base character
  plus combining marks (`VTERM_MAX_CHARS_PER_CELL` of them). The renderer encodes
  them to UTF-8 together so a combining mark stays on its base glyph.
- **`width`**: wide characters occupy two cells; the second is a `width == 0`
  continuation the renderer skips.
- **Colours are pre-resolved** to 8-bit RGB by `cell_from_screen()`
  (`src/cell.c`). If the foreground/background was "default", the corresponding
  `F_FG`/`F_BG` bit is *not* set, and the renderer substitutes its theme colours.
- **`F_REVERSE`** swaps fg/bg at draw time (see [render-pipeline.md](render-pipeline.md)).

`cell_from_screen()` is the only conversion point, used both when storing
scrollback lines and when reading live cells.

## The scrollback ring

libvterm keeps only the on-screen rows. When a line scrolls off the top, libvterm
hands it to ptx through the `sb_pushline` callback; ptx stores it in a growable
array (`Scrollback` in `src/app.h`, code in `src/buffer.c`):

```c
typedef struct { SbCell *cells; int cols; } SbLine;
typedef struct { SbLine *lines; int len; int cap; } Scrollback;
```

- `buffer_push_line()` converts the incoming `VTermScreenCell` row to an
  `SbLine` of `SbCell` and appends it.
- `sb_trim()` enforces the `scrollback_limit` (default `MAX_SCROLLBACK`,
  5000) by dropping the **oldest** line when over the cap.
- `buffer_pop_line()` is the reverse, used when scrolled-back content
  re-enters the live screen (e.g. after a resize grows the screen).
- `buffer_clear()` drops everything (the `sb_clear` callback, e.g. on a full
  reset).

The ring is **not** a circular buffer in memory; it is a plain array that
`memmove`s the tail down when the oldest line is dropped. At 5000 lines this is
rare enough that simplicity wins.

## The combined buffer: history + live screen

The screen the user scrolls over is the scrollback followed by the current
libvterm screen. Renderer and selection address it with a **combined row index**:

```
index:  0         …   sb.len-1 │ sb.len        …   sb.len+rows-1
content: [ scrollback ring ]  │ [ live libvterm screen ]
```

`combined_get_cell(app, index, col, &out)` (`src/buffer.c`) is the single access
point:

- if `index < sb.len`, read from the scrollback ring (no lock);
- otherwise it is live: `row = index - sb.len`, and the read takes
  `vterm_lock`, calls `vterm_screen_get_cell()`, and converts via
  `cell_from_screen()`.

It always fills `out` (blank regions become zeroed cells), so the renderer can
paint backgrounds even on empty cells.

## The viewport: which rows are visible

The viewport is modelled the way a GTK `GtkAdjustment` models one, because ptx's
toolkit layer mirrors GTK:

- `value` = number of lines scrolled **up** from the bottom. `0` means the live
  screen; larger values reach further into history.
- `upper` = `sb.len + rows` (total addressable lines).
- `page_size` = `rows` (how many fit on screen).

`viewport_offset(app)` returns `value`. The renderer starts at:

```c
int start = app->sb.len - viewport_offset(app);   /* combined index of the top row */
```

and draws `rows` rows from there. So at `value == 0`, `start == sb.len` and only
the live screen is drawn; as you scroll up, `value` grows and `start` moves into
the ring.

The scrollbar (`src/scrollbar.c`, `src/range.c`) is just a view of this
adjustment. It is **inverted** (`ptx_range_set_inverted(true)`) so that the live
screen sits at the bottom of the trough, which is how a terminal scrollbar is
expected to behave.

### Keeping the view stable

When lines are pushed or popped, `viewport_offset_clamp()` re-clamps `value`
against the new `upper` so the text under the cursor does not jump. Selections
are stored in **combined coordinates**, so they stay on the same text while the
view scrolls.

## Font metrics → grid size

The number of rows and columns is derived from the window and the font, not the
other way round. `recompute_layout()` (`src/layout.c`):

```c
cols = (width - SCROLLBAR_W) / glyph_w;
rows =  height / glyph_h;
```

`glyph_w` / `glyph_h` come from laying out a single `"M"` with the font
(`src/main.c`). The result is applied with `vterm_set_size()` (under the lock)
and reported to the child with `ptx_io_set_winsize()` so the program reflows.

## Summary

- Cells are compact `SbCell`s, converted once by `cell_from_screen()`.
- History is a growable array of `SbLine`, capped by `scrollback_limit`.
- The renderer and selection use **combined indices** over
  scrollback + live screen.
- The viewport is a GTK-style adjustment whose `value` counts lines scrolled up.

## History

- **`64e1a6a` — Scrollback and copy/paste.** The ring and the combined buffer
  were introduced together with selection, because both need to address history
  that libvterm does not keep. This is why selections are stored in *combined*
  coordinates.
- **`b195177` — Scrollbar made GTK-like.** The viewport became a proper
  `GtkAdjustment` and the scrollbar a `GtkRange` view of it; the inverted range
  (`value 0` at the bottom) was set here.
- **`47277b5` — Inverted scrollbar fixed.** The scrollbar was *drawn*
  non-inverted while the viewport counts lines *up* from the live screen, so the
  thumb sat at the top and dragging down scrolled into history. Fixed by
  normalising the slider over `upper - lower - page_size` and negating the drag
  delta, matching `gtkrange.c`.
- **`39b6b7f` — Zero-width slider.** The UI-layer split (`a970997`) passed a
  spread of `0` to the geometry, so the slider rect was zero pixels wide and
  painted nothing. The fix passes the real `THUMB_WIDTH` and is pinned by
  `tests/test_scrollbar.c`.
