---
title: "Cursor blink ignores DECTCEM; bare CSI s homes the cursor and breaks TUI quit"
date: 2026-12-19T00:00:00
category: terminal-rendering
related: [tech-other]
sources: [N]
original_query: "1. when I start ptx and start other program like nvim or opencode, text cursor does not blink and keep disappearing, 2. when I quit opencode, screen does not clear out"
---

# Cursor blink ignores DECTCEM; bare `CSI s` homes the cursor

## Symptoms

1. Inside a full-screen TUI (`opencode`, `nvim`) the text cursor **disappears
   and reappears**, and never behaves like the TUI's cursor.
2. **Quitting `opencode` leaves the screen un-cleared**: the shell's next prompt
   appears at the top-left over the restored scrollback instead of below the
   previous prompt.

Both were reproduced headlessly (no X, no Wayland window): libvterm driven with
byte streams captured from the real programs through a PTY, plus the actual
`render_terminal_cells()` on SDL's `dummy` driver. See
`scripts/diagnostics/cursor-alt/`.

## Finding 1 — ptx never reads the cursor-visibility flag

`DECTCEM` (`ESC[?25h` / `ESC[?25l`) is reported by libvterm through the
`settermprop` callback (immediately, `VTERM_PROP_CURSORVISIBLE`) and reiterated
through the `movecursor` callback's `visible` argument.
`vterm_state_get_cursorpos()` (which `src/render.c:draw_cursor()` uses) carries
no visibility information.

`src/terminal.c:cb_movecursor()` discarded `visible` (`(void)visible`), and no
`settermprop` handler existed, so `draw_cursor()` painted a blinking cursor
every 500 ms regardless of what the application asked for.

Captured `opencode` startup/repaint stream (24×80, ~44 KB):

- `?25h` / `?25l` toggles: **125 / 124**. Each frame is
  `?2026h ?25l <paint> ?25h ?2026l`, i.e. the cursor is hidden for the whole
  paint.
- Across 123 `?2026` flush points (the end of each frame), the app wants the
  cursor **hidden after 122 of them** and visible only at the very end.

`renderpath_probe` (real `render_terminal_cells()`) lit the cursor cell in
**16/30** sampled frames — a fixed 500 ms blink, not the app's intent.

ptx also does not implement `?2026` (synchronized output); libvterm ignores it,
so repaints happen mid-frame.

## Finding 2 — bare `CSI s` is parsed as DECSLRM, which homes the cursor

The vendored neovim/libvterm (commit `934bc2f`, version 0.3.3) has **no
`CSI s` (SCP, save cursor) handler**. In `libvterm/src/state.c`, `on_csi()`
dispatches `case 0x73:` (ASCII `s`) to **DECSLRM** (set left/right margins),
which unconditionally ends with:

```c
// Setting the scrolling region restores the cursor to the home position
state->pos.row = 0;
state->pos.col = 0;
```

`opencode` sends `ESC[?25l ESC[s ESC[?1049h ESC[s ...`. The bare `ESC[s` therefore
moves the cursor to `(0,0)` **before** `?1049h`, so `?1049h` saves `(0,0)` as the
primary cursor. On `?1049l` the cursor is restored to `(0,0)` instead of the
shell prompt position, and the shell's next prompt overwrites the top of the
restored scrollback — "the screen did not clear".

`bisect_probe` (40 shell lines, prompt at `(23,8)`): cursor moves to `(0,0)` at
the `ESC[s ESC[?1049h` bytes; after `?1049l` it is `(0,0)`. `scp_probe` shows the
same stream with `ESC[s`→`ESC7` / `ESC[u`→`ESC8` (DECSC/DECRC) rewritten before
libvterm: cursor after quit `(23,8)`, next prompt written at `(23,13)`.

This is upstream behaviour, not a local change (`libvterm/README.md` records
"Local modifications: None"). AGENTS.md forbids editing `libvterm/`, so the fix
belongs in ptx.

## Fixes

- **Cursor**: the reader mirrors DECTCEM into `app->cursor_visible` from both
  `cb_settermprop()` (fires on the mode change) and `cb_movecursor()` (carries
  the mode on movement). `draw_cursor()` only blinks while the application
  wants the cursor visible, and draws nothing when it is hidden.
- **`CSI s` / `CSI u`**: a new streaming normaliser, `src/scp.c` / `src/scp.h`,
  sits on the PTY→engine boundary and rewrites a *bare* `ESC[s`→`ESC 7`
  (DECSC) and `ESC[u`→`ESC 8` (DECRC), the exact meaning the applications
  intend. It is an incremental state machine (a sequence split across two reads
  is still recognised) and copies OSC/DCS/APC/PM/SOS strings and every other
  CSI through untouched. The reader thread feeds each chunk through it before
  `vterm_input_write()`, so the engine only sees well-formed sequences.

This keeps ptx's own sources clean: the vendored libvterm stays byte-for-byte
upstream, and the dialect adaptation lives in one small, testable module.

- **Blinking**: kept on by default for a visible cursor (`CURSOR_BLINK_HALF_US`
  in `src/render.c`). The fix was never to stop blinking; it was to stop
  blinking a cursor the program hid.

## Finding 3 — the blink was self-scheduled from inside a render (idle freeze)

Reported again after the first fix, this time in **plain `bash`** with no TUI at
all. Reproduced with `scripts/diagnostics/cursor-alt/shellloop_probe.c` (a real
shell behind the real reader thread + main loop, sampling the cursor cell):

- before: **0 frames in 3 s** while idle;
- after: 6 frames, 5 on/off transitions — the cursor blinks.

Cause: `render_terminal_cells()` advanced the blink *and* set the dirty flag
only when the phase flipped. Rendering only ran when the frame was already
dirty, so on an idle terminal nothing ever marked it dirty, no render happened,
the phase never flipped, and the dirty flag was never set again — a deadlock.
The cursor froze, and if it froze in the "off" phase it looked missing.

Fix: blink is driven by a timer source in the main loop (`blink_tick()` in
`src/main.c`, 500 ms) that marks the frame dirty, independent of rendering. The
phase is a pure function of the clock (`cursor_blink_on()` in `src/render.c`).
`tests/test_blink.c` pins that the phase flips with time and that a render does
not re-arm the blink.
- **Synchronized output (`?2026`)**: the same normaliser reports `CSI ? 2026 h/l`
  (`PtxStreamSignals.sync_output`). The reader stores `sync_active` and a 1 s
  deadline (`SYNC_TIMEOUT_US`); the main loop holds presentation via
  `ptx_application_set_presentation_paused()` while it is set, so opencode's
  per-frame batches commit in one piece. Terminal state advances regardless.

## Reference

`docs/escape-sequences.md` documents each sequence ptx handles with its standard
source (ECMA-48, DEC STD 070, *XTerm Control Sequences*, Contour `?2026`) and
measured usage in `opencode`/`nvim`/`bash`, including the byte/hex layout of the
`?`-private modes.

## Reproduction

`scripts/diagnostics/cursor-alt/run.sh` builds and runs every probe:

| probe | shows |
| --- | --- |
| `cursor_probe.c` | visibility is not queryable via `get_cursorpos` |
| `combined_probe.c` | ptx's scrollback + live-screen indexing |
| `opencode_probe.c` | primary screen state after a real opencode stream |
| `dectcem_probe.c` | 122/123 frames want the cursor hidden |
| `render_probe.c` | ptx draws a cursor the app hid |
| `renderpath_probe.c` | real renderer blinks 16/30 frames |
| `realistic_probe.c` | next prompt at row 0 after quit (the bug) |
| `bisect_probe.c` | `ESC[s` moves the cursor to `(0,0)` |
| `scp_probe.c` | rewrite puts the prompt back at `(23,8)` (the fix) |
| `shellloop_probe.c` | idle shell: frames over time (before fix: 0 frames in 3 s) |
| `liveloop_probe.c` | opencode through the real reader + main loop |

`capture.py` / `capture_nvim.py` record the PTY streams used by the probes.

## Files

- `src/scp.c`, `src/scp.h` — streaming normaliser (bare `CSI s`/`u` → DECSC/DECRC)
- `src/terminal.c` — mirror DECTCEM in `cb_settermprop`/`cb_movecursor`; feed
  each chunk through the normaliser in the reader
- `src/app.h` — `cursor_visible` field
- `src/render.c` — `draw_cursor()` honours `cursor_visible`
- `src/main.c` — initialise `cursor_visible`
- `scripts/diagnostics/cursor-alt/` — probes and captured streams
- `tests/test_cursor.c` — regression tests for both symptoms
- `CMakeLists.txt` — build `scp.c`; add the `cursor` test
