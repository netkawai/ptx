# Events and frames

This document covers the main thread: how input becomes terminal input, when a
frame is drawn, and how synchronized output (`?2026`) batches presentation.

## The main loop

```c
while (app.running) {
    ptx_main_context_iteration(app.main_context, true, 4);  /* poll + 4 ms */

    /* ?2026: hold presentation while a program batches a frame. */
    bool pause = ptx_atomic_int_get(&app.sync_active) != 0;
    if (pause && ptx_get_monotonic_time() > app.sync_deadline_us) {
        ptx_atomic_int_set(&app.sync_active, 0);            /* safety timeout */
        pause = false;
    }
    ptx_application_set_presentation_paused(app.application, pause);

    if (app_take_dirty(&app))
        render_terminal_cells(&app);
}
```

Three things happen each pass:

1. **Events.** `ptx_main_context_iteration()` runs due timer sources (notably the
   blink timer) and dispatches up to all pending window events to `handle_event`,
   then sleeps for at most 4 ms.
2. **Presentation gate.** Decide whether the back-end may present this frame
   (the `?2026` handling, below).
3. **Draw.** If the dirty bit is set, build and present one frame.

The 4 ms sleep caps the loop at ~250 Hz and keeps it from spinning; it does not
make the terminal laggy, because a real event wakes the iteration immediately.

## Events

Window events are normalised by the back-end into `PtxEvent` (defined in
`src/ptx_types.h`, modelled on GDK) and handed to `handle_event()` in
`src/main.c`:

| Event | Meaning | What ptx does |
| --- | --- | --- |
| `CLOSE_REQUEST` | window close button | `app.running = false` |
| `CONFIGURE` | window resized | `recompute_layout(width, height)` |
| `EXPOSE` | back buffer is undefined (shown/restored/display-changed) | mark dirty |
| `TEXT` | typed text | `terminal_write()` the UTF-8, scroll to end |
| `KEY_PRESS` / `KEY_RELEASE` | key down/up | map to bytes via `handle_key()` |
| `SCROLL` | wheel / touchpad | `scroll_view_wheel()` |
| `BUTTON_PRESS` / `BUTTON_RELEASE` | mouse click | menu / scrollbar / selection |
| `MOTION_NOTIFY` | pointer moved | scrollbar hover / selection drag / menu hover |

Two event types are **not** GTK events and exist because the back-end needs
them: `EXPOSE` (GTK4 repaints through the frame clock; SDL's back buffer is
undefined after expose/resize, so ptx repaints explicitly) and `TEXT` (typed
text separate from key presses).

Most handlers end with `app_mark_dirty()` or a call that does. Movement that
changes nothing (e.g. motion outside the scrollbar) intentionally does not, so a
mouse drifting across the terminal does not force redraws.

### Resize

`CONFIGURE` calls `recompute_layout()` (`src/layout.c`), which:

1. recomputes `cols`/`rows` from the new size and the font metrics;
2. `vterm_set_size()` (under the lock) so libvterm rewraps;
3. `ptx_io_set_winsize()` so the child program learns the new size
   (it will get `SIGWINCH` and reflow);
4. reconfigures the viewport adjustment;
5. drops any selection/menu that no longer makes sense;
6. marks dirty.

### Key mapping

`handle_key()` (`src/input.c`) converts a key + modifier state into the bytes the
terminal expects (application cursor keys, etc.), then `terminal_write()` sends
them. `terminal_write()` is the only intended way to write *to* the PTY.

## Presentation batching: `?2026` (synchronized output)

Synchronized output lets a program bracket a redraw:

```
CSI ? 2026 h    begin batch (BSU)   -- "don't present until I say so"
… many small writes that repaint the screen …
CSI ? 2026 l    end batch (ESU)     -- "present it all now"
```

without which a fast terminal can show a half-drawn frame (tearing). It is not
in ECMA-48 or xterm; see [../escape-sequences.md](../escape-sequences.md) §4.

### How ptx implements it

The rule from the spec: **keep processing, only defer presenting.** So ptx does
*not* stop parsing or stop updating state — it only stops *presenting*.

A whole frame often arrives in one 4 KB read (`?2026h … ?2026l`); in that case
only the last toggle in the chunk is acted on, so `sync_active` ends up `0` and
the frame is presented normally — the entire frame is already in the buffer, so
there is nothing to hold back. Holding matters when the begin and end land in
*different* reads, which is the common case for a large frame.

1. The reader's stream normaliser (`src/scp.c`) recognises `CSI ? 2026 h/l` and
   reports it in `PtxStreamSignals.sync_output`; the bytes still go to libvterm
   unchanged.
2. The reader stores it on the app: `sync_active` (atomic) and, on set, a
   deadline `sync_deadline_us = now + SYNC_TIMEOUT_US` (1 s).
3. The main loop reads `sync_active` and calls
   `ptx_application_set_presentation_paused(app, pause)`.
4. In the back-end, `ptx_renderer_end()` still **draws** the frame into the back
   buffer while paused, but does not `SDL_RenderPresent`; it sets
   `present_pending = true`.
5. When the mode resets (or the deadline passes), presentation resumes and the
   held frame is presented once.

```
reader:  vterm parses ?2026h …(frame)… ?2026l   →  sync_active, deadline
main:    draw frame (held)                          draw frame (held)
main:    ?2026l seen / timeout → present the last held frame
```

### Why a timeout

A program that sets `?2026h` and crashes before `?2026l` would otherwise freeze
the display forever. After `SYNC_TIMEOUT_US` (1 s) ptx presents anyway, as other
terminals do. This is a guard, not a correctness path: normal programs close
the batch in a few milliseconds.

### Why state must keep advancing

Because parsing never pauses, the buffer is always current. The held frame is
just the *latest* state at the moment presentation resumes, so a batch always
shows a complete picture — never a mid-frame one.

## Frame timing summary

| Trigger | Marks dirty | Presents |
| --- | --- | --- |
| PTY output | reader, after each chunk | on next loop pass (unless `?2026` held) |
| Key / text / mouse / scroll | event handler | on next loop pass |
| Resize / expose | layout / expose handler | on next loop pass |
| Blink timer (500 ms) | if cursor could be visible | on next loop pass |
| `?2026l` seen | reader | the held frame |
| `?2026` timeout | main loop | the held frame |

## Summary

- The loop polls events, applies the `?2026` gate, and draws on dirty.
- One handler per event type; most mark dirty, input goes to the PTY.
- `?2026` defers only presentation — parsing and state always continue — with a
  1 s safety timeout.

## History

- **`47277b5` — `PTX_EVENT_EXPOSE` and the alt screen.** Before this, expose /
  restore / display-change were ignored and resize left stale pixels, because
  SDL's back buffer is undefined after each of them. The fix added the `EXPOSE`
  event (a ptx extension; GTK4 repaints through `gdk_surface_queue_render()`)
  and enabled the alternate screen *before* the screen reset so a TUI's exit
  restored the primary screen cleanly.
- **`39b6b7f` — frame timing under the toolkit split.** The UI-layer split
  (`a970997`) changed how a frame is built; this follow-up repaired the scrollbar
  regression and pinned the frame output with a CPU-scene test.
- **Dec 2026 — `?2026` presentation gate.** The main loop gained
  `ptx_application_set_presentation_paused()`, and the stream normaliser began
  reporting `?2026` toggles. This is why the loop reads `sync_active` and a
  deadline *before* deciding to present.
- **Dec 2026 — blink timer.** `blink_tick()` was registered as a main-context
  timeout so an idle terminal still redraws; see [cursor.md](cursor.md). It is one
  more source that marks dirty, exactly like an event.
