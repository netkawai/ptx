# The render pipeline

One frame is produced by `render_terminal_cells()` in `src/render.c`. It runs on
the main thread, at most once per dirty bit, and always redraws the whole
window — ptx does not keep a damage-rectangle diff (see "Why full repaint"
below).

```
render_terminal_cells(app):
    1. ptx_renderer_begin()          → a fresh PtxScene
    2. ptx_renderer_clear(bg)        → fill the window with the theme background
    3. draw_cells()                  → every cell: background, selection, glyph
    4. ptx_scrollbar_render()        → the right-edge scrollbar
    5. draw_cursor()                 → the text cursor (see cursor.md)
    6. draw_context_menu()           → the right-click menu, if open
    7. ptx_renderer_end()            → draw the scene, present it
```

Steps 3–6 only *append* to the scene; nothing touches pixels until step 7. That
keeps the whole frame consistent and lets the toolkit back-end swap the drawing
implementation.

## The scene

`PtxScene` is ptx's mirror of a GTK4 `GtkSnapshot` / `GskRenderNode`. The frame
builder appends primitive nodes:

- `ptx_snapshot_append_color(scene, color, rect)` — a filled rectangle;
- `ptx_snapshot_append_colored_text(scene, layout, color, x, y)` — a run of
  shaped text;
- `ptx_snapshot_push_*` / `ptx_snapshot_pop` — translate / rounded-clip scopes.

The SDL3 back-end (`src/shim.c`) records these as draw commands and replays them
in `ptx_renderer_end()`, then presents. A CPU scene flavour exists for tests and
screenshots (`ptx_scene_cpu_new`, `ptx_scene_get_pixels`).

## Step 3: `draw_cells()`

This is where the terminal is actually "drawn". It walks a rectangle of the
**combined buffer** (see [cells-and-scrollback.md](cells-and-scrollback.md)):

```c
int start = app->sb.len - viewport_offset(app);   /* top visible row */
for (row = 0 … rows-1)
    for (col = 0 … cols-1) {
        combined_get_cell(app, start + row, col, &cell);
        …
    }
```

For each cell, in order:

### a. Colours

Start from the theme defaults and override from the cell:

```c
PtxColor fg = DEFAULT_FG, bg = BACKGROUND;
if (cell.flags & F_FG) fg = cell.fg_r/g/b;
if (cell.flags & F_BG) bg = cell.bg_r/g/b;
if (cell.flags & F_REVERSE) swap(fg, bg);
```

`F_REVERSE` (SGR 7) swaps foreground and background at draw time, so a reversed
cell paints a solid block of its foreground colour.

### b. Background

A rectangle is painted only when there *is* one to paint:

```c
if (has_bg || rev) append_color(scene, bg, cell_rect);
```

A cell with the default background needs nothing — `ptx_renderer_clear()` in
step 2 already filled the window with `BACKGROUND`. This is why TUIs that paint
`48;5;<n>` everywhere get a solid coloured frame, while a plain shell stays on
the theme background.

### c. Selection

If the cell is inside the selection, a translucent blue overlay is appended
*after* the background and *before* the glyph, so text stays readable:

```c
if (cell_selected(app, index, col)) append_color(scene, selection_blue, cell_rect);
```

Selection coordinates are combined-buffer rows, so a selection survives
scrolling.

### d. The glyph

Blank cells (`chars[0] == 0`) and wide-char continuations (`width == 0`) stop
here. Otherwise:

1. **Box-drawing / block / braille** (U+2500–U+257F, U+2580–U+259F,
   U+2800–U+28FF) are drawn as **geometry**, not font glyphs, by
   `boxdraw_draw()`. See below.
2. **Everything else** is encoded from `char`s to UTF-8 and shaped with the font
   via `ptx_text_get_layout()`, then appended as coloured text. The selected
   text backend shapes and rasterizes glyphs: native CoreText/CoreGraphics on
   macOS (`macos/src/text_coretext.c`), stb_truetype on Linux
   (`src/text_stbtt.c`), native DirectWrite on Windows
   (`ms-windows/src/text_dwrite.c`), or SDL3_ttf as an optional fallback
   (`src/text_sdlttf.c`); SDL3 composites the resulting textures.

## Box-drawing as geometry

`src/boxdraw.c` draws box-drawing, block, and braille characters as line and
rectangle geometry instead of asking the font. The reasons (`src/boxdraw.h`):

- a monospace font's glyph advance rarely equals the cell metrics, so vertical
  strokes break at every row boundary;
- fonts leave strokes slightly detached, so horizontal lines do not join across
  cells;
- most monospace faces lack the double-line set (U+256D..U+257F) that
  `opencode` and other TUIs use heavily — they would render as `.notdef` boxes.

Drawing the strokes ourselves guarantees pixel-perfect joins at any font size,
which is also what foot, kitty, alacritty and wezterm do.

`boxdraw_has_codepoint()` decides; `boxdraw_draw()` appends the geometry for one
cell rectangle in the given colour.

## Text shaping and caching notes

Each cell builds a short UTF-8 string (the base codepoint plus any combining
marks) and asks the toolkit to lay it out with `app->font`. Text that does not
fit the cell is still emitted at the cell origin; the monospace font is chosen so
a glyph's advance matches `glyph_w`.

## Steps 4–6 in brief

- **Scrollbar** (`src/scrollbar.c`): drawn in the `SCROLLBAR_W` gutter from the
  viewport adjustment. It is inverted so the live screen is at the bottom.
- **Cursor** (`draw_cursor`): see [cursor.md](cursor.md) — its own rules.
- **Context menu** (`src/menu.c`): a small overlay drawn only while open;
  its geometry is shared with hit-testing so the drawn menu and the clicks can
  never disagree.

## Why full repaint

`ptx_renderer_clear()` fills the background every frame and all cells are
re-appended, rather than tracking and redrawing only damaged regions. libvterm
does report damage rectangles (`cb_damage`), but ptx deliberately ignores their
coordinates and repaints the whole window:

- correctness is trivial — there is no way to leave a stale region;
- the scene is recorded, not rasterised, so an unchanged frame is cheap;
- resizes, scrollback and the alternate screen all change large areas at once.

The cost is linear in `rows × cols` per frame, which is tiny for a terminal. If
it ever matters, the damage rectangles are already available to drive an
optimisation.

> This full-repaint policy was vindicated by `47277b5`: after a resize or
> unminimise SDL's back buffer is undefined, and the only reliable fix was to
> repaint the whole window on `PTX_EVENT_EXPOSE`. Partial damage would have had
> to special-case that anyway.

## History of the frame builder

- **`3696240` — UTF-8 mode.** Before libvterm ran in UTF-8, multibyte glyphs
  were decoded through the 94-character GL charset, so `opencode`'s box-drawing
  UI came out as stray `b`s. Switching the engine to UTF-8 is what makes the
  per-cell `chars` → UTF-8 re-encoding in step 3d meaningful.
- **`db47ca7` — Box-drawing as geometry.** The `boxdraw` branch of step 3d was
  added here; the motivation is in `sessions/memory/2026-11-16-draw-box-drawing-characters-as-geometry.md`
  (hollow squares, detached strokes, missing double-line set).
- **`a970997` — Scene-based frame builder.** `render.c` stopped calling the
  renderer directly and began appending to a `PtxScene`, so the back-end could be
  swapped. Steps 1–7 are the shape this split produced.
- **`47277b5` — Alternate screen + expose.** The background is cleared by
  `ptx_renderer_clear()` every frame partly because an expose can leave an
  undefined back buffer; see also [events-and-frames.md](events-and-frames.md).

## Summary

- One function, seven steps, full repaint.
- Cells: background (only when non-default / reversed), selection, then glyph.
- Box-drawing/block/braille are geometry; other glyphs are font text.
- Everything is appended to a scene; the back-end presents it at the end.
