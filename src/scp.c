#include "scp.h"

#include <stdbool.h>

/*
 * Incremental stream normaliser. See scp.h for why it exists and what it
 * guarantees.
 *
 * The function is a small state machine: each byte is classified by the state
 * its predecessor put the parser in, so no look-ahead or buffering is needed.
 * Two transformations are possible:
 *
 *   - a bare "ESC [ s" / "ESC [ u" becomes "ESC 7" / "ESC 8" (DECSC/DECRC);
 *   - a private "CSI ? 2026 h" / "CSI ? 2026 l" is *reported* through
 *     @signals while being copied unchanged, because synchronized output is a
 *     presentation hint the engine ignores.
 *
 * Every other byte is copied unchanged.
 */

#define SYNC_OUTPUT_MODE "2026"

/* True if the CSI being finalised is the private mode "?2026" (synchronized
 * output). The caller then maps the final byte h/l to set/reset. */
static bool is_sync_output_mode(const PtxScpRewriter *rw) {
    if (!rw->csi_private) return false;
    if (rw->csi_len != sizeof(SYNC_OUTPUT_MODE) - 1) return false;
    for (size_t i = 0; i < rw->csi_len; i++)
        if (rw->csi_params[i] != SYNC_OUTPUT_MODE[i]) return false;
    return true;
}

void ptx_scp_init(PtxScpRewriter *rw) {
    if (!rw) return;
    rw->state = PTX_SCP_NORMAL;
    rw->csi_len = 0;
    rw->csi_private = 0;
}

size_t ptx_scp_rewrite(PtxScpRewriter *rw, const char *src, size_t n,
                       char *dst, size_t cap, PtxStreamSignals *signals) {
    size_t out = 0;
    if (signals) signals->sync_output = -1;

    for (size_t i = 0; i < n && out < cap; i++) {
        unsigned char c = (unsigned char)src[i];

        switch (rw->state) {
        /* Ordinary text: only ESC can start a construct. */
        case PTX_SCP_NORMAL:
            if (c == 0x1b)
                rw->state = PTX_SCP_ESC;
            dst[out++] = (char)c;
            break;

        /* After ESC: classify the construct by its introducer. */
        case PTX_SCP_ESC:
            if (c == '[') {
                rw->state = PTX_SCP_CSI;
            } else if (c == ']' || c == 'P' || c == '_' || c == '^' ||
                       c == 'X') {
                rw->state = PTX_SCP_STRING;
            } else if (c == 0x1b) {
                rw->state = PTX_SCP_ESC;      /* ESC ESC: keep waiting */
            } else {
                rw->state = PTX_SCP_NORMAL;   /* two-byte escape, copied */
            }
            dst[out++] = (char)c;
            break;

        /* Just after "ESC [". A final byte here is the bare CSI s/u we
         * normalise; a 0x20..0x3f byte (parameter or "?") starts a
         * parameterised CSI. */
        case PTX_SCP_CSI:
            if (c == 's' || c == 'u') {
                dst[out++] = 0x1b;
                dst[out++] = c == 's' ? '7' : '8';
                rw->state = PTX_SCP_NORMAL;
            } else if (c >= 0x20 && c < 0x40) {
                rw->csi_len = 0;
                rw->csi_private = (c == '?');
                if (c >= '0' && c <= '9') {
                    rw->csi_params[rw->csi_len++] = (char)c;
                }
                rw->state = PTX_SCP_CSI_ARGS;
                dst[out++] = (char)c;
            } else {
                rw->state = PTX_SCP_NORMAL;
                dst[out++] = (char)c;
            }
            break;

        /* Inside a parameterised CSI: copy until the final byte, collecting
         * the digits so a "?2026" can be recognised. */
        case PTX_SCP_CSI_ARGS:
            dst[out++] = (char)c;
            if (c >= 0x40 && c <= 0x7e) {
                rw->state = PTX_SCP_NORMAL;
                /* "CSI ? 2026 h/l": observe synchronized output. */
                if (signals && (c == 'h' || c == 'l') &&
                    is_sync_output_mode(rw)) {
                    signals->sync_output = (c == 'h') ? 1 : 0;
                }
            } else if (c >= '0' && c <= '9') {
                if (rw->csi_len < sizeof(rw->csi_params))
                    rw->csi_params[rw->csi_len++] = (char)c;
            }
            break;

        /* Inside a string sequence: ends at BEL or ST. */
        case PTX_SCP_STRING:
            dst[out++] = (char)c;
            if (c == 0x07) {
                rw->state = PTX_SCP_NORMAL;
            } else if (c == 0x1b) {
                rw->state = PTX_SCP_STRING_ESC;
            }
            break;

        /* Inside a string, after ESC: "ESC \" is ST, anything else resumes
         * the string. */
        case PTX_SCP_STRING_ESC:
            dst[out++] = (char)c;
            rw->state = (c == '\\') ? PTX_SCP_NORMAL : PTX_SCP_STRING;
            break;
        }
    }
    return out;
}
