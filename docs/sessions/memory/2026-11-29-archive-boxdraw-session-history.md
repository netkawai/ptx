---
title: "Archive box-drawing session transcripts and probes in the repo"
date: 2026-11-29T00:00:00
category: process
related: [terminal-rendering]
sources: [N]
original_query: "dig all previous sessions of this repo to solve the issue for the box drawing issue, retrieve all conversations and created temporary scripts and save them inside this repo"
---

# Archive box-drawing history in the repo

## Problem

The box-drawing fix happened across two sessions, and every probe used to
find it lived in `/tmp/opencode/*.c`, which is not durable. A third regression
would mean re-deriving the same measurements (glyph advances, ink extents,
join gaps) from scratch.

## Decision

Keep the evidence in-tree:

- `docs/sessions/boxdraw/README.md` — the timeline and which session did what.
- `docs/sessions/boxdraw/1-scrollbar-gtk4-and-boxdraw.md`,
  `2-utf8-mode-b-glyph-investigation.md` — transcripts exported from
  `~/.local/share/opencode/opencode.db`, tool inputs verbatim, outputs
  collapsed.
- `scripts/diagnostics/boxdraw/` — the eleven probes, recovered verbatim,
  with a README mapping each one to what it proved.

The probes stay out of CMake/CTest: they are one-off, depend on fonts that
may not exist, and the durable checks are already `tests/test_boxdraw.c` and
`tests/test_utf8.c`.

## Extracting sessions later

```sh
sqlite3 ~/.local/share/opencode/opencode.db \
  "select id, title from session_v2 where directory like '%/ptx'"
sqlite3 ~/.local/share/opencode/opencode.db \
  "select data from session_message where session_id='ses_…' order by seq"
```

Each row is JSON: user rows carry `text`, assistant rows carry
`content[]` with `text` / `tool` (name + `state.input`) entries. Writing
tool inputs verbatim is enough to recover scripts; the outputs are noise.

## Gotchas

- `/tmp/opencode` is not a backup. Anything worth keeping from a debugging
  session belongs under `scripts/diagnostics/`.
- `scripts/fix-macos-install-names.sh`, deleted when libvterm was vendored,
  was also recovered here from the transcript, with a header explaining it is
  parked.

## Files

- `docs/sessions/boxdraw/` — README + two transcripts
- `scripts/diagnostics/boxdraw/` — probes + README
- `scripts/fix-macos-install-names.sh` — recovered, unwired
