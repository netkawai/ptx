# The text cursor

The cursor is a single shape drawn on top of the cells, but its behaviour spans
three layers: libvterm owns *where* it is and *whether the program wants it*; ptx
owns *when* it blinks; and the renderer decides *whether to draw it this frame*.

## Where the cursor "is"

libvterm tracks the cursor position. ptx reads it, under the engine lock:

```c
VTermPos cur;
vterm_state_get_cursorpos(vterm_obtain_state(app->vterm), &cur);
```

`cur` is a **live-screen** row/column (not a combined-buffer index). That is why
the cursor is only drawn when the viewport is at the live screen — there is no
cursor in the scrollback.

## What determines whether we draw it

`draw_cursor()` (`src/render.c`) draws the cursor only when **all** of these hold:

| Condition | Source | Why |
| --- | --- | --- |
| `cursor_visible` | DECTCEM (`?25h`/`?25l`) | the program may have hidden it |
| `viewport_offset(app) == 0` | viewport | no cursor when scrolled into history |
| `cursor_blink_on()` | ptx blink clock | the blink "off" phase |
| position inside the grid | libvterm | defensive: never draw out of bounds |

If any fails, nothing is drawn and the cell underneath shows through.

When it *is* drawn, it is a translucent white box over the whole cell:

```c
PtxColor color = { 1, 1, 1, 140/255 };            /* ~55% white overlay */
PtxRect r = rect(cur.col * glyph_w, cur.row * glyph_h, glyph_w, glyph_h);
ptx_snapshot_append_color(scene, &color, &r);
```

Because it is appended *after* the cells, it overlays whatever glyph is there.

## DECTCEM: the program's switch (`?25h` / `?25l`)

A program can hide the cursor with `ESC[?25l` and show it with `ESC[?25h`. This
is **DECTCEM** ("Text Cursor Enable Mode"); see
[../escape-sequences.md](../escape-sequences.md) §1.

Full-screen programs hide the cursor for the duration of each repaint and show it
at the end. Measured: `opencode` sends `?25l`/`?25h` on **every** frame (114 each
in a short session); `nvim` toggles it per redraw. So the honest state is usually
"hidden".

libvterm reports the mode through two callbacks, and ptx mirrors **both** into
the atomic `app->cursor_visible` (`src/terminal.c`):

- `cb_settermprop()` — fires the instant `VTERM_PROP_CURSORVISIBLE` changes;
- `cb_movecursor()` — carries the current visibility on every cursor move.

`cursor_visible` is an `int` accessed with `ptx_atomic_int_*` because it is
written on the reader thread and read on the main thread.

> **Why this matters.** An earlier ptx drew a cursor regardless of DECTCEM, so
> a TUI that hid the cursor still showed a blinking box — the "cursor does not
> blink / keeps disappearing" report. The fix is simply: *if the program wants no
> cursor, draw none.*

## Blinking

Blinking is on by default for a **visible** cursor. Neither `opencode` nor
`nvim` sends `?12` (the blink on/off mode), so ptx applies the mainstream policy:
a visible cursor blinks, a hidden one is not drawn.

The phase is a pure function of the clock:

```c
#define CURSOR_BLINK_HALF_US 500000ULL   /* 500 ms on, 500 ms off */
bool cursor_blink_on(void) {
    return (ptx_get_monotonic_time() / CURSOR_BLINK_HALF_US) % 2 == 0;
}
```

### The blink is scheduled by a timer, not by drawing

This is the single most important design rule for the cursor:

> **Rendering must never be what schedules the next blink.**

An earlier version advanced the blink *inside* `render_terminal_cells()` — it
flipped the phase and set the dirty bit, but only when a frame was already being
drawn. The loop only draws when dirty, so on an **idle** terminal:

```
nothing sets dirty → no draw → phase never flips → dirty never set → frozen cursor
```

The cursor froze, and if it froze in the "off" phase it looked permanently
missing. This reproduced with a plain `bash` prompt, with no TUI involved.

The fix moves scheduling into the main loop with a timer source:

```c
/* src/main.c */
static bool blink_tick(void *user_data) {
    TerminalApp *app = user_data;
    if (ptx_atomic_int_get(&app->cursor_visible) && viewport_offset(app) == 0)
        app_mark_dirty(app);          /* request a frame → the phase advances */
    return true;                      /* keep ticking every 500 ms */
}
…
ptx_main_context_timeout_add(app.main_context, 500, blink_tick, &app);
```

So every 500 ms the loop wakes, marks dirty if a cursor could be visible, and the
next draw reads the *current* phase from the clock. Idle or busy, it blinks.

`tests/test_blink.c` pins both properties: the phase flips with time, and a draw
does **not** re-arm the blink.

## Interaction with output

Because the phase is read from the clock at draw time, output and blink do not
fight: a redraw caused by program output simply draws the cursor in whatever
phase is current. The timer only guarantees that *something* redraws when there
is no output.

## Interaction with `?2026`

Synchronized output defers *presentation* (see
[events-and-frames.md](events-and-frames.md)) but not state: the cursor's
position and visibility advance regardless. The blink timer can mark dirty during
a `?2026` batch; that frame is simply held until the batch closes.

## Reflow and resize

On resize the cursor position is clamped by libvterm to the new grid. ptx re-reads
it every frame, so nothing to do — but the blink timer checks
`viewport_offset(app) == 0`, and a resize recomputes the viewport, so the cursor
resumes blinking at the live screen after a resize.

## Summary

- **Position** and **visibility** come from libvterm; position is live-screen
  only.
- **Visibility** is mirrored from DECTCEM into an atomic flag and is authoritative:
  hidden ⇒ not drawn.
- **Blink** is a clock function; a 500 ms timer marks dirty so it advances even
  when idle.
- The cursor is a 55%-white box appended last (before the menu), over its cell.

## History

Every rule above is the result of a specific bug. They were fixed in three waves
and are recorded in `sessions/memory/2026-12-19-cursor-visibility-and-csi-s.md`.

### 1. The cursor ignored DECTCEM (Dec 2026)

Originally `draw_cursor()` always drew a blinking box; libvterm's
`movecursor` callback received `visible` but it was discarded
(`(void)visible`), and no `settermprop` handler existed. Full-screen TUIs hide the
cursor on **every** frame (`opencode`: 114 `?25l`/114 `?25h` per short session),
so a blinking box appeared where the program wanted none — the "cursor does not
blink / keeps disappearing" report.

Fix: mirror DECTCEM into `app->cursor_visible` from both `cb_settermprop` and
`cb_movecursor`, and gate `draw_cursor()` on it. Pinned by
`tests/test_cursor.c`.

### 2. `CSI s` overwrote the prompt position (Dec 2026)

Not the cursor *shape* but the cursor *position* after a full-screen program
quit. libvterm's fork parses a bare `ESC[s` as DECSLRM, which homes the cursor to
`(0,0)`; `opencode` sends it just before `?1049h`, so `?1049l` restored the cursor
to the top and the next prompt overwrote the scrollback. Fix: the stream
normaliser (`src/scp.c`) rewrites a bare `ESC[s`→`ESC 7`, `ESC[u`→`ESC 8`. See
[events-and-frames.md](events-and-frames.md) and
[../escape-sequences.md](../escape-sequences.md) §2.

### 3. The blink froze when idle (Dec 2026)

Reported again in plain **bash**. `render_terminal_cells()` advanced the blink
*and* set dirty only when the phase flipped, but it only ran when already dirty —
so an idle terminal never drew, the phase never flipped, and the cursor froze
(looking gone if it froze "off"). Reproduced with
`scripts/diagnostics/cursor-alt/shellloop_probe.c`: **0 frames in 3 s** before the
fix, 6 frames / 5 on/off transitions after.

Fix: blink scheduling moved to a timer (`blink_tick()` in `src/main.c`); the
phase became a pure clock function (`cursor_blink_on()`). Pinned by
`tests/test_blink.c` — **rendering must never schedule the blink.**
