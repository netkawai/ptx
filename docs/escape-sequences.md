# Escape sequences ptx relies on

This document records, for each control sequence ptx interprets or emits, **where
the sequence is defined** (standard or de-facto reference) and **how real
programs actually use it** (measurements from `opencode`, `nvim`, and the
`bash`/readline shell, captured through a PTY).

It exists so the behaviour in `src/` can be justified against a source rather
than against intuition, and so the two places where the vendored libvterm's
dialect differs from what applications send are written down in one place.

## How each entry is laid out

- **Sequence** — the bytes, with mnemonics.
- **Standard** — the authoritative definition.
- **Reality** — how a real program emits it, with counts from the captured
  streams (see "Capturing the evidence" below).
- **ptx behaviour** — what ptx does with it and where the code is.

Notation: `ESC` = `0x1b`, `CSI` = `ESC [`. `h`/`l` are DECSET/DECRST (set/reset
a private mode).

## Byte layout and hex values

Every `?`-private mode is one 8-byte sequence built from the same skeleton; only
the ASCII digits of the mode number and the final `h`/`l` change:

```
ESC   [    ?    2     0     2     6     h
0x1B  0x5B 0x3F 0x32  0x30  0x32  0x36  0x68   ← "CSI ? 2026 h" (begin sync)
```

`CSI ? 2026 l` ends in `0x6C` (`l`) instead of `0x68` (`h`). The fixed prefix is
`1B 5B 3F` — `ESC`, `[`, `?`; the `?` (`0x3F`) is what makes it a *private* mode.

| Byte | Hex | ASCII | Meaning |
| --- | --- | --- | --- |
| 1 | `0x1B` | ESC | control sequence introducer |
| 2 | `0x5B` | `[` | (with ESC) forms CSI, `ESC [` |
| 3 | `0x3F` | `?` | private-mode marker |
| 4… | `0x30`–`0x39` | `0`–`9` | mode number, one decimal digit per byte |
| last | `0x68` / `0x6C` | `h` / `l` | DECSET (set) / DECRST (reset) |

The private modes ptx cares about, spelled out in hex:

| Mode | Sequence | Bytes (hex) |
| --- | --- | --- |
| Cursor show | `CSI ? 25 h` | `1B 5B 3F 32 35 68` |
| Cursor hide | `CSI ? 25 l` | `1B 5B 3F 32 35 6C` |
| Cursor blink on | `CSI ? 12 h` | `1B 5B 3F 31 32 68` |
| Cursor blink off | `CSI ? 12 l` | `1B 5B 3F 31 32 6C` |
| Alt screen enter | `CSI ? 1049 h` | `1B 5B 3F 31 30 34 39 68` |
| Alt screen leave | `CSI ? 1049 l` | `1B 5B 3F 31 30 34 39 6C` |
| Sync-output begin | `CSI ? 2026 h` | `1B 5B 3F 32 30 32 36 68` |
| Sync-output end | `CSI ? 2026 l` | `1B 5B 3F 32 30 32 36 6C` |

For reference, the non-private save/restore pair and their DEC equivalents:

| Sequence | Bytes (hex) | Meaning |
| --- | --- | --- |
| `CSI s` | `1B 5B 73` | SCP — save cursor (ANSI.SYS) |
| `CSI u` | `1B 5B 75` | RCP — restore cursor |
| `ESC 7` | `1B 37` | DECSC — save cursor (full state) |
| `ESC 8` | `1B 38` | DECRC — restore cursor |

ptx's normaliser recognises `CSI ? 2026 h/l` by matching the collected
parameter bytes against `"2026"` in `src/scp.c`; the final byte (`0x68`/`0x6C`)
selects set vs reset.

---

## 1. DECTCEM — text cursor visibility

| | |
| --- | --- |
| Sequence | `CSI ? 25 h` (show), `CSI ? 25 l` (hide) |
| Mnemonic | DECTCEM, "Text Cursor Enable Mode" |
| Standard | DEC STD 070 §5.4.2; VT220 §4.6.7; DEC VT510 manual; listed in *XTerm Control Sequences* under DECSET/DECRST `Ps = 2 5`. Default is **visible**. |
| Scope | Visibility only. A hidden cursor keeps its position, still moves, and text is still written at it. |

### Reality

Both full-screen programs hide the cursor for the duration of each repaint and
show it again at the end, so the cursor is *hidden most of the time* while the
program is drawing:

| Program | `?25h` | `?25l` | Pattern |
| --- | --- | --- | --- |
| `opencode` | 114 | 114 | every frame is `?2026h ?25l <paint> ?25h ?2026l` |
| `nvim` | 71 | 69 | toggles per redraw |
| `bash` + readline | 0 | 0 | leaves the cursor alone |

A terminal that ignores DECTCEM and blinks its own cursor will therefore show a
cursor the program asked to hide — the symptom that started this investigation.

### ptx behaviour

libvterm reports DECTCEM through two callbacks, and ptx mirrors both into
`TerminalApp.cursor_visible`:

- `cb_settermprop()` — `VTERM_PROP_CURSORVISIBLE`, fires the instant the mode
  changes (`src/terminal.c`);
- `cb_movecursor()` — carries the current visibility on every cursor move.

`draw_cursor()` (`src/render.c`) checks this flag and, when the program has
hidden the cursor, draws nothing. Blink remains on by default for a *visible*
cursor (see §3).

---

## 2. CSI s / CSI u — save / restore cursor (SCP / RCP)

| | |
| --- | --- |
| Sequence | `CSI s` (save), `CSI u` (restore) |
| Mnemonic | SCP / RCP; also called SCOSC / SCORC (SCO console) |
| Standard | Originated in MS-DOS ANSI.SYS (1983), adopted by SCO. Documented in *XTerm Control Sequences* as "Save cursor, available only when DECLRMM is disabled (SCOSC, also ANSI.SYS)" / "Restore cursor (SCORC, also ANSI.SYS)". |
| Scope | Position only — not attributes, charset, origin mode or pending wrap. Use `ESC 7` / `ESC 8` (DECSC/DECRC) for the full state. |

### The DECSLRM collision

`CSI s` is overloaded:

- **`CSI Pl ; Pr s`** is **DECSLRM** (Set Left and Right Margins): DEC STD 070
  §5.4.3, VT510; used for the horizontal scrolling region. It only takes effect
  while **DECLRMM** (`CSI ? 69 h`) is set, and *setting the margins moves the
  cursor to the home position*.
- **`CSI s` with no parameters** is SCP save-cursor — but only when DECLRMM is
  **reset**. XTerm disambiguates exactly this way (`CASE_ANSI_SC`).

### Reality

| Program | `ESC[s` | `ESC[u` | Context |
| --- | --- | --- | --- |
| `opencode` | 2 | 1 | `… ?25l ESC[s ?1049h ESC[s …` and an `ESC[u` during startup |
| `nvim` | 0 | 0 | uses `?1049` save/restore instead |
| `bash` | 0 | 0 | — |

`opencode` sends a bare `ESC[s` immediately before `ESC[?1049h`, exactly the
"save the shell cursor, then enter the alternate screen" idiom.

### The libvterm divergence

The vendored neovim/libvterm does **not** implement SCP/RCP. In
`libvterm/src/state.c`, `on_csi()` maps `case 0x73` (ASCII `s`) to DECSLRM
unconditionally, and DECSLRM ends with:

```c
// Setting the scrolling region restores the cursor to the home position
state->pos.row = 0;
state->pos.col = 0;
```

So a bare `ESC[s` homes the cursor to `(0,0)` instead of saving it. Because
`opencode` sends it *before* `?1049h`, the saved position becomes `(0,0)`, and
on `?1049l` the cursor is restored to `(0,0)` — the next shell prompt overwrites
the top of the restored scrollback ("the screen did not clear").

### ptx behaviour

ptx normalises the stream on the PTY→engine boundary (`src/scp.c`,
`src/scp.h`). It rewrites a **bare** `ESC[s`→`ESC 7` (DECSC) and
`ESC[u`→`ESC 8` (DECRC), which is exactly what the programs mean. A
parameterised CSI (`ESC[5s`, DECSLRM) and every OSC/DCS/APC/PM/SOS string are
copied through untouched, so no payload byte is reinterpreted. The normaliser is
incremental, so a sequence split across two reads is still recognised.

---

## 3. Blinking cursor

| | |
| --- | --- |
| Sequence | `CSI ? 12 h` (start blinking), `CSI ? 12 l` (stop blinking) |
| Mnemonic | att610 — an AT&T VT610 extension, not DEC |
| Standard | *XTerm Control Sequences*: DECSET `Ps = 1 2` start blinking cursor, DECRST `Ps = 1 2` stop. |
| Cursor shape | `CSI Ps SP q` (DECSCUSR), VT510; `Ps` 0–6 selects block/underline/bar, blinking or steady. |

### Reality

Neither `opencode` nor `nvim` sends `?12`; both only toggle
visibility (`?25`) and rely on the terminal's own blink policy. So a terminal
that blinks a *visible* cursor by default behaves like the mainstream ones.

### ptx behaviour

ptx blinks a *visible* cursor every 500 ms (`CURSOR_BLINK_HALF_US` in
`src/render.c`); it does not implement `?12`/DECSCUSR shape selection and uses a
steady blink policy plus DECTCEM, which matches what `opencode`/`nvim` rely on.

**The blink is driven by a timer, not by drawing.** A timer source in the main
loop (`blink_tick()` in `src/main.c`, 500 ms) marks the frame dirty so the
cursor keeps toggling while the program is idle. The phase itself is a pure
function of the clock (`cursor_blink_on()`). This is important: an earlier
version advanced the blink *inside* `render_terminal_cells()`, which only runs
when the frame is already dirty — so on an idle terminal nothing set dirty, no
render happened, the phase never flipped, and the cursor froze (looking missing
if it froze in the "off" phase). This reproduced with a plain `bash` prompt, with
no TUI involved. `tests/test_blink.c` pins both properties (the phase flips with
time; rendering does not re-arm the blink).

---

## 4. Synchronized output (?2026)

| | |
| --- | --- |
| Sequence | `CSI ? 2026 h` (begin / BSU), `CSI ? 2026 l` (end / ESU) |
| Status | **Not** in ECMA-48 and **not** in xterm (xterm ignores it and answers DECRQM with `0`). Community extension: the *Synchronized Output* document kept by the Contour terminal project, first proposed after iTerm2's synchronized updates, now using a DEC private mode instead of the rarer DCS form. |
| Query | `CSI ? 2026 $ p` (DECRQM) → reply `CSI ? 2026 ; Ps $ y`, `Ps` = 0 not recognised, 1 set, 2 reset. |
| Semantics | Between `h` and `l` the terminal keeps consuming output but does not present it; on `l` it presents everything written in between as one frame, removing tearing from a screen redrawn as many small writes. |

### Reality

| Program | `?2026h` | `?2026l` | Note |
| --- | --- | --- | --- |
| `opencode` | 112 | 112 | one pair per frame, wrapped around `?25l … ?25h` |
| `nvim` | 0 | 0 | does not use it in this capture |
| `bash` | 0 | 0 | — |

Adoption is broad among modern terminals (Contour, foot, WezTerm, Ghostty,
kitty, Alacritty, iTerm2, VTE, Windows Terminal, xterm.js; relayed by tmux 3.4+)
but **absent in xterm** and Apple Terminal. Terminals so far impose a timeout
(typically ~1 s) and render anyway, so a crashed application cannot freeze the
display.

### ptx behaviour

`opencode` wraps every frame in `CSI ? 2026 h` … `CSI ? 2026 l`; `nvim` does not
in the capture. ptx honours it as a presentation hint: while the mode is set the
reader keeps parsing (state always advances) but the main loop holds
presentation, so the frame is committed in one piece. A 1 s safety timeout
(`SYNC_TIMEOUT_US`, `src/app.h`) guards a program that never clears it. The
normaliser reports the toggles (`PtxStreamSignals.sync_output`), and the toolkit
holds the frame through `ptx_application_set_presentation_paused()`.

---

## 5. Alternate screen (?1049) — for reference

| | |
| --- | --- |
| Sequence | `CSI ? 1049 h` / `CSI ? 1049 l` |
| Standard | *XTerm Control Sequences*: 1047 switch buffers, 1048 save/restore cursor, 1049 = 1047 + 1048. |
| Reality | One `?1049h`/`?1049l` pair per session in both `opencode` and `nvim`. |

`?1049` performs its own save and restore of the cursor. ptx enables the
alternate screen with `vterm_screen_enable_altscreen()` (`src/main.c`) so the
primary screen is restored on exit; it relies on libvterm for the buffer switch
and on §2 for the cursor position around it.

---

## Capturing the evidence

The counts above come from byte streams captured through a PTY, not from
inspection of source code:

```sh
python3 scripts/diagnostics/cursor-alt/capture.py opencode build/opencode-raw.bin
python3 scripts/diagnostics/cursor-alt/capture_nvim.py build/nvim-raw.bin
```

The replay probes under `scripts/diagnostics/cursor-alt/` feed those streams
through libvterm (and the real renderer) to demonstrate the behaviour; see the
session note `2026-12-19-cursor-visibility-and-csi-s.md`.

## Sources

- ECMA-48 / ISO 6429 — control functions (C0/C1, CSI, OSC, DCS, ST).
- DEC STD 070 and the VT220 / VT510 programmer references — DECTCEM, DECSLRM,
  DECLRMM, DECSCUSR.
- *XTerm Control Sequences* (Dickey, `ctlseqs`) — the de-facto reference for
  DEC private modes, SCP/RCP, DECSLRM and `?1049`.
- Contour terminal, *Synchronized Output* (vt-extensions) — mode `?2026`.
