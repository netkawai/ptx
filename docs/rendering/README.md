# Terminal rendering

This folder documents ptx's core: how bytes from a program become pixels on the
screen, and how the text cursor is drawn.

ptx does not render glyphs itself from scratch; it decodes the terminal stream
with **libvterm**, keeps a compact copy of the cells it needs, and paints those
cells through a small GTK4-shaped toolkit layer over SDL3. These documents
describe that pipeline layer by layer, with the data that flows between them.

Read them in order:

| File | Covers |
| --- | --- |
| [architecture.md](architecture.md) | The whole pipeline and the threads/dirty model. Start here. |
| [cells-and-scrollback.md](cells-and-scrollback.md) | `SbCell`, the scrollback ring, the combined buffer, the viewport. |
| [render-pipeline.md](render-pipeline.md) | `render_terminal_cells()`: clear, cells, box-drawing, text, scrollbar, cursor, menu. |
| [cursor.md](cursor.md) | Everything about the cursor: position, DECTCEM, blink, why it once froze. |
| [events-and-frames.md](events-and-frames.md) | Input events, when a frame is drawn, `?2026` presentation batching. |

## The one-paragraph version

A background thread reads the PTY, normalises the byte stream, and feeds it to
libvterm. libvterm calls back into ptx on every change (cell damage, cursor
move, scrollback push, mode change); those callbacks update ptx's small state
(the scrollback ring and a few flags) and set a **dirty** bit. The main thread
runs the event loop; whenever it sees the dirty bit, it draws one frame by
reading a rectangle of cells out of the **combined buffer** (scrollback + live
screen) and appending shapes and text to a scene, which the toolkit presents.
The cursor is just one more shape, drawn last-but-one, gated by its own rules.

## Constants you will see referenced

All in `src/app.h` unless noted:

| Name | Value | Meaning |
| --- | --- | --- |
| `FONT_SIZE` | `16.0f` | point size the font is opened at |
| `SCROLLBAR_W` | `12` | pixels reserved on the right edge for the scrollbar |
| `MAX_SCROLLBACK` | `5000` | default history depth (`[ptx] scrollback`) |
| `CURSOR_BLINK_HALF_US` | `500000` | cursor half-period, in `src/render.c` |
| `SYNC_TIMEOUT_US` | `1000000` | `?2026` safety timeout |

The rest of this folder assumes those.

## How this code got here

The current design is the endpoint of a series of fixes. Each rule in the
following documents usually exists because something broke without it, so the
commit history is the best argument for the shape of the code. Commits up to
`47277b5` are in git; the cursor-visibility, `CSI s`, and `?2026` work in
December 2026 is the current uncommitted change (see
`sessions/memory/2026-12-19-cursor-visibility-and-csi-s.md`).

| When / commit | Change | Why (the bug it fixed) |
| --- | --- | --- |
| `64e1a6a` | Scrollback and copy/paste | keep history beyond libvterm's screen |
| `b195177` | Scrollbar semantics closer to GTK4 | inverted range, `GtkRange` paging |
| `db47ca7` | Box-drawing as geometry (`src/boxdraw.c`) | `opencode` panels showed `□`, stray `b`, dotted borders |
| `3696240` | Vendor libvterm; UTF-8 mode | non-ASCII decoded as 94-char GL set → stray `b` |
| `a970997` | GTK4/GLib-shaped toolkit layer (`src/ptx*.h`, `src/shim.c`) | keep the backend swappable; high-level code must not name SDL |
| `47277b5` | Alt screen enabled before reset; `PTX_EVENT_EXPOSE`; inverted scrollbar | TUI quit/resize left stale pixels |
| `39b6b7f` | Positive slider width | UI-layer split regressed the scrollbar to zero width |
| Dec 2026 (in tree) | DECTCEM mirrored; `CSI s`→DECSC normaliser (`src/scp.c`); `?2026` presentation pause; blink moved to a timer | cursor hidden/flickering; prompt overwrote scrollback after quit; idle blob "disappearing" in plain bash |

The per-topic documents repeat the relevant rows with more detail.

For the durable decision record (architecture summary, cursor policy, and the
same history in table form), see
`sessions/memory/2026-12-19-terminal-rendering-and-cursor.md`.

