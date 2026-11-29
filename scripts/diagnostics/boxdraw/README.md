# Box-drawing diagnostics (archived)

These are the throwaway probes used while diagnosing the "box characters
render as `b` / hollow squares" bug in November 2026. They were originally
written to `/tmp/opencode/*.c` and lost when `/tmp` was cleared; they have
been recovered verbatim from the OpenCode session store.

They are **not** part of the build and are not wired into CTest. Each one is a
standalone `main()`:

```sh
# font/engine probes (SDL3 + SDL3_ttf only)
cc -std=c11 -o /tmp/boxdraw-probe scripts/diagnostics/boxdraw/panel.c \
   $(pkg-config --cflags --libs sdl3 sdl3-ttf)

# probes that exercise the real boxdraw module
cc -std=c11 -Isrc -o /tmp/boxdraw-fixed \
   scripts/diagnostics/boxdraw/fixed.c src/boxdraw.c \
   $(pkg-config --cflags --libs sdl3 sdl3-ttf)

SDL_VIDEODRIVER=dummy /tmp/boxdraw-fixed
```

`face.c` was written against an older SDL3_ttf and passes `const char *` to
`TTF_GetNumFontFaces`, which now takes a `TTF_Font *`; it needs that one call
fixed before it compiles. Everything else builds as-is. All probes were
recorded verbatim, not patched.

## What each probe established

| File | Purpose | Finding |
| --- | --- | --- |
| `repro.c` | Draw an opencode-style panel through `render.c`'s grid | Reproduced broken borders and `□` corners |
| `x.c` | Compare two fonts' logical glyph sizes vs ink extents | `─` / `│` are 11 px wide / 21 px tall in a 10×20 cell |
| `glyphs.c` | One glyph per cell, the way ptx lays out | `╭╮` draw as notdef boxes |
| `face.c` | `TTF_FontHasGlyph` per codepoint across faces | LiberationMono lacks U+256D–U+2570 |
| `junc.c` | Inspect `┼` bitmap and its advance | `┼` is fine; earlier "detached boxes" were a harness artefact |
| `vscan.c` | Scan a vertical `│` column for ink rows | 1 px gap at the cell bottom → dotted borders |
| `diag.c` | Has-glyph + ink-pixel count per codepoint | Confirms AdwaitaMono covers the set |
| `panel.c` | Full panel, per-cell layout, BMP dump | Shows leftover seams along the row |
| `sizes.c` | Advance of every U+2500–U+257F | Most box glyphs do not match the cell advance |
| `fixed.c` | Same panel via the new procedural `boxdraw_draw()` | Corners, `║`, `╞`, `╡` all correct |
| `join.c` | Check for blank rows/columns across consecutive cells | Zero gaps in all four directions after the fix |

The two bugs these probes separated:

1. **Font** — missing glyphs and advances that do not equal the cell size.
   Fixed by drawing U+2500–U+259F procedurally (`src/boxdraw.c`, commit
   `db47ca7`).
2. **Engine** — libvterm running in non-UTF-8 mode, so box glyphs never
   reached `boxdraw` at all and collapsed to `b` cells. Fixed by
   `vterm_set_utf8(app.vterm, 1)` in `src/main.c` (commit `3696240`), pinned by
   `tests/test_utf8.c`.

See `docs/sessions/boxdraw/` for the full transcripts and
`docs/sessions/memory/2026-11-16-*.md` for the decisions.

## Harness gotchas worth remembering

- In C string literals, `"\xe2\x94\x82b"` parses `\x82b` as one hex escape.
  Split the literal: `"\xe2\x94\x82" "b"`.
- `SDL_RenderReadPixels` on a hidden window smaller than the drawn area
  returns stale rows — size the window to exactly what you read.
- Advancing columns by `TTF_GetStringSize()` per glyph makes wide glyphs
  overlap and looks like renderer corruption. Advance by the grid cell.
