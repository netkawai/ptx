---
title: "PTX_DEBUG hex dump overflowed its line buffer"
date: 2026-12-19T00:00:00
category: diagnostics
related: [tech-other]
sources: [N]
original_query: "start new ptx, I want to see"
---

# `PTX_DEBUG` hex dump overflowed its line buffer

## Symptom

Running ptx with `PTX_DEBUG=pty` aborted with:

```
*** stack smashing detected ***: terminated
```

Nothing was wrong with the terminal or the shell — the crash was in ptx's own
debug tracer, so a debug session could never run to completion.

## Cause

`ptx_debug_bytes()` in `src/shim.c` formats a hex dump into a fixed stack
buffer sized for too little:

```c
char line[3 * 32 + 32];        /* 128 bytes */
…
w += sprintf(line + w, "%02x ", p[off + i]);   /* 3 bytes  */
line[w++] = printable_or_dot;                  /* +1 byte  */
line[w++] = ' ';                               /* +1 byte  */
```

Each of the 32 bytes writes **5** characters (`"xx "` + placeholder + space), so
a full row needs `32 * 5 = 160` bytes plus the terminator — 33 bytes past the
128-byte buffer. It only triggered on a full 32-byte row, and only when
`PTX_DEBUG` was set (the function returns early otherwise), which is why normal
runs were fine.

Introduced in `c809607` ("serial: add PTX_DEBUG tracing…").

## Fix

Size the buffer for the real worst case:

```c
char line[32 * 5 + 1];   /* 161 bytes */
```

Confirmed with AddressSanitizer: before, `stack-buffer-overflow` at
`src/shim.c` in `ptx_debug_bytes`; after, a `PTX_DEBUG=pty` run completes cleanly.

## Lesson

Debug/diagnostic code paths are still real code. When a helper formats into a
fixed buffer, derive the bound from the actual per-item width rather than
estimating, and exercise it with the sanitizer on.

## Files

- `src/shim.c` — `ptx_debug_bytes()` buffer size
