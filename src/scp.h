#ifndef PTX_SCP_H
#define PTX_SCP_H

#include <stddef.h>

/*
 * ptx toolkit: terminal input-stream normaliser.
 *
 * The terminal's byte stream flows from the PTY reader to the libvterm engine.
 * This module sits on that boundary. It does two things, both driven by the
 * same incremental parse:
 *
 *   1. normalise: describe the stream in the dialect ptx's engine expects
 *      (a bare "ESC [ s"/"ESC [ u" is rewritten to DECSC/DECRC, see below);
 *   2. observe:   report presentation-mode toggles the engine ignores
 *      (synchronized output, "CSI ? 2026 h/l") back to the caller.
 *
 * It is a pure, incremental filter: the only state is its parser position, so
 * the same bytes always produce the same output and a sequence split across
 * two reads is still handled because the state carries over. It never holds
 * bytes back; its output length is never greater than its input length.
 *
 * ## Why normalise
 *
 * The vendored neovim/libvterm has no SCP/RCP handler: a bare "ESC [ s" is
 * dispatched to DECSLRM (set left/right margins), which homes the cursor to
 * (0,0), and "ESC [ u" falls through. Applications use "ESC [ s" / "ESC [ u" to
 * save and restore the cursor around full-screen mode -- opencode sends
 * "ESC[?25l ESC[s ESC[?1049h". The save lands on the wrong position, so leaving
 * the alternate screen restores the cursor to (0,0) and the next shell prompt
 * overwrites the top of the scrollback. SCP/RCP mean exactly what DECSC/DECRC
 * ("ESC 7" / "ESC 8") mean, so the normaliser rewrites that one spelling. It
 * rewrites only a *bare* CSI s/u; OSC/DCS/APC/PM/SOS strings and every other
 * CSI are copied through untouched, so no payload byte is reinterpreted.
 *
 * ## Why observe
 *
 * "CSI ? 2026 h/l" (synchronized output) is a rendering hint the engine does
 * not implement: the screen state must keep advancing, only *presentation* is
 * deferred. The engine ignores the sequence, so the reader reports the toggles
 * here and the main loop decides when to present. See docs/escape-sequences.md
 * §4.
 */

/* The normaliser's parser position. Each state names the construct its next
 * byte is being read inside; only two of them (PTX_SCP_CSI and its argument
 * state) can produce a rewrite or a mode report. */
typedef enum {
    PTX_SCP_NORMAL,      /* ordinary text */
    PTX_SCP_ESC,         /* saw ESC, expecting the introducer */
    PTX_SCP_CSI,         /* saw "ESC [", no parameter/intermediate yet */
    PTX_SCP_CSI_ARGS,    /* inside a parameterised CSI (ESC [ ...) */
    PTX_SCP_STRING,      /* inside an OSC/DCS/APC/PM/SOS string */
    PTX_SCP_STRING_ESC,  /* inside a string, after ESC (may begin ST) */
} PtxScpState;

/* Presentation-mode changes observed in one chunk. */
typedef struct {
    /* Non-zero if the chunk set synchronized output ("CSI ? 2026 h"), zero if
     * it reset it ("CSI ? 2026 l"), -1 if it did neither. A chunk containing
     * several toggles reports the last one. */
    int sync_output;
} PtxStreamSignals;

/* One normaliser instance. Treat the fields as private; create it with
 * ptx_scp_init() and feed it with ptx_scp_rewrite(). */
typedef struct {
    PtxScpState state;
    /* Accumulator for the current CSI parameter string, so a "CSI ? 2026 h/l"
     * can be recognised. Bounded: anything longer is not a mode we observe. */
    char        csi_params[16];
    size_t      csi_len;
    int         csi_private;   /* the CSI began with '?' */
} PtxScpRewriter;

/* Resets @rw to the start of the stream. Call once before the first chunk. */
void ptx_scp_init(PtxScpRewriter *rw);

/*
 * ptx_scp_rewrite:
 * @rw: the normaliser, previously set up with ptx_scp_init()
 * @src: the incoming bytes
 * @n: number of bytes in @src
 * @dst: destination buffer, at least @cap bytes
 * @cap: destination capacity
 * @signals: (out) (optional): presentation-mode toggles seen in this chunk
 *
 * Transforms the next @n bytes and writes the result to @dst. Returns the
 * output length. @signals, when given, is initialised and filled with any
 * ``?2026`` toggles seen, so the caller can defer presentation.
 *
 * The output is never longer than the input (a rewritten "ESC [ s", 3 bytes,
 * becomes "ESC 7", 2 bytes), so a caller that reads fixed-size chunks can pass
 * a buffer of the chunk size as @cap and never overflow. If @dst would run out
 * of room the remaining bytes are dropped rather than split; with @cap at
 * least @n this cannot happen.
 */
size_t ptx_scp_rewrite(PtxScpRewriter *rw, const char *src, size_t n,
                       char *dst, size_t cap, PtxStreamSignals *signals);

#endif /* PTX_SCP_H */
