# Box-drawing issue: recovered session history

Archive of every past OpenCode session in this repo that touched the
box-drawing bug ("opencode's borders show up as `b` / hollow squares"),
plus the throwaway probes those sessions wrote.

Recovered from the local OpenCode session store
(`~/.local/share/opencode/opencode.db`, tables `session_v2`,
`session_message`). Tool outputs are collapsed; tool inputs are verbatim.

## Sessions, in order

| # | Session | File | What it did |
| --- | --- | --- | --- |
| 1 | `ses_e19d5b49…` — *Scrollback scrollbar API for GTK4* | [1-scrollbar-gtk4-and-boxdraw.md](1-scrollbar-gtk4-and-boxdraw.md) | Started as a GTK4-compatible scrollbar refactor; its second half is the original box-drawing investigation. Found the **font-side** defects and wrote `src/boxdraw.c` (commit `db47ca7`). |
| 2 | `ses_e19c489c…` — *Boxing board renders "b" glyphs* | [2-utf8-mode-b-glyph-investigation.md](2-utf8-mode-b-glyph-investigation.md) | Root-caused the remaining `b` glyphs to libvterm **not running in UTF-8 mode**. Vendored libvterm, added the one-line fix and `tests/test_utf8.c` (commit `3696240`). |
| — | `ses_e19ac1c5…` — *Labwc background missing with Xwayland* | not archived | Unrelated to box drawing; only checked for continuity. |

## Throwaway scripts, recovered

The probes lived in `/tmp/opencode/*.c` and were deleted at the end of the
session. They are restored under
[`scripts/diagnostics/boxdraw/`](../../../scripts/diagnostics/boxdraw/) with a
README explaining what each one proved.

## Timeline of the fix

1. **Symptom** — `opencode` inside ptx shows `bbbb` and hollow squares
   instead of panel borders.
2. **Font layer** (`db47ca7`) —
   - Liberation Mono has no `╭╮╰╯` (U+256D–U+2570), so SDL_ttf drew notdef.
   - Box glyph advances ≠ cell size (`─` 11 px in a 10 px cell, `│` 21 px in
     a 20 px cell), so strokes overlapped or fell short.
   - Glyphs sit on the baseline while ptx draws at the cell top, leaving a
     1 px seam between rows.
   → Draw U+2500–U+259F procedurally as rectangles in `src/boxdraw.c`.
3. **Engine layer** (`3696240`) — `vterm_new()` leaves `mode.utf8 = 0` and
   ptx never called `vterm_set_utf8()`. Each byte of `┌` (`e2 94 8c`) went
   through the 94-character GL charset and collapsed to `0x62` (`b`, which is
   U+2409 in DEC Special Graphics). Because the cells never held
   U+2500..U+257F, `boxdraw_has_codepoint()` never matched and the procedural
   renderer was never reached.
   → `vterm_set_utf8(app.vterm, 1)` after `vterm_new()`, regression-tested by
   `tests/test_utf8.c`.

Both layers were real; fixing only one leaves visible defects.

## Related notes

- `docs/sessions/memory/2026-11-16-draw-box-drawing-characters-as-geometry.md`
- `docs/sessions/memory/2026-11-16-libvterm-must-run-in-utf8-mode.md`
- `docs/sessions/memory/2026-11-16-vendor-libvterm-as-shared-lib.md`
