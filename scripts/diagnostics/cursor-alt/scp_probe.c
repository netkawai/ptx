/* Tests the proposed ptx-side workaround for CSI s (SCP): libvterm's neovim
 * fork misparses a bare "ESC [ s" as DECSLRM (set left/right margins) and
 * homes the cursor to (0,0). Real apps (opencode, neovim) use "ESC [ s" to
 * *save* the cursor, so on leaving a full-screen app the next shell prompt is
 * written over the top of the restored scrollback.
 *
 * The workaround rewrites "ESC [ s" -> "ESC 7" (DECSC, save cursor) and
 * "ESC [ u" -> "ESC 8" (DECRC, restore cursor), which is exactly what the
 * apps mean and what this libvterm does parse.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vterm.h>

/* rewrite_scp: copy @src into @dst, translating CSI s / CSI u to DECSC/DECRC
 * while skipping OSC / DCS / APC / PM / SOS strings. Returns the new length. */
static size_t rewrite_scp(const char *src, size_t n, char *dst, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; i < n && o + 8 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c != 0x1b) { dst[o++] = (char)c; continue; }
        /* Copy the escape introducer. */
        dst[o++] = (char)c;
        if (i + 1 >= n) break;
        unsigned char next = (unsigned char)src[i + 1];
        if (next == ']' || next == 'P' || next == '_' || next == '^' ||
            next == 'X') {
            /* String sequence: copy verbatim until ST (ESC \) or BEL. */
            i += 1;
            dst[o++] = (char)next;
            while (i + 1 < n) {
                unsigned char a = (unsigned char)src[i + 1];
                if (a == 0x07) {
                    dst[o++] = (char)a; i++;
                    break;
                }
                if (a == 0x1b && i + 2 < n && src[i + 2] == '\\') {
                    dst[o++] = (char)a; dst[o++] = '\\'; i += 2;
                    break;
                }
                i++;
                dst[o++] = (char)a;
            }
            continue;
        }
        if (next == '[') {
            /* CSI: find the final byte (0x40..0x7e). */
            size_t j = i + 2;
            while (j < n && (unsigned char)src[j] >= 0x20 &&
                   (unsigned char)src[j] < 0x40)
                j++;
            if (j < n) {
                unsigned char final = (unsigned char)src[j];
                /* A bare "CSI s" / "CSI u" (no parameters, no intermediate)
                 * is SCP/RCP; rewrite it. */
                if ((final == 's' || final == 'u') && j == i + 2) {
                    dst[o++] = final == 's' ? '7' : '8';
                    i = j;
                    continue;
                }
                /* Copy the whole CSI sequence verbatim. */
                dst[o++] = '[';
                for (size_t k = i + 2; k <= j; k++) dst[o++] = src[k];
                i = j;
                continue;
            }
        }
        /* Other escape: just continue the loop (the next byte is copied). */
    }
    return o;
}

static VTerm *make_term(VTermScreen **vts_out) {
    VTerm *vt = vterm_new(24, 80);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(vts, 1);
    vterm_screen_reset(vts, 1);
    *vts_out = vts;
    return vt;
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "build/opencode-raw.bin";
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 2; }
    static char data[1 << 20];
    size_t n = fread(data, 1, sizeof(data), f);
    fclose(f);
    if (n >= 2 && memcmp(data + n - 2, "^C", 2) == 0) n -= 2;   /* capture echo */

    static char rewritten[2 << 20];
    size_t rn = rewrite_scp(data, n, rewritten, sizeof(rewritten));

    for (int pass = 0; pass < 2; pass++) {
        VTermScreen *vts;
        VTerm *vt = make_term(&vts);
        for (int i = 0; i < 40; i++) {
            char line[64];
            int len = snprintf(line, sizeof(line), "shell output line %d\r\n", i);
            vterm_input_write(vt, line, (size_t)len);
        }
        vterm_input_write(vt, "PROMPT$ ", 8);
        if (pass == 0)
            vterm_input_write(vt, data, n);
        else
            vterm_input_write(vt, rewritten, rn);

        VTermPos p;
        vterm_state_get_cursorpos(vterm_obtain_state(vt), &p);
        vterm_input_write(vt, "PS1$ ", 5);
        VTermPos p2;
        vterm_state_get_cursorpos(vterm_obtain_state(vt), &p2);
        printf("%s: cursor after quit (%d,%d); next prompt written at "
               "(%d,%d)\n", pass ? "with rewrite " : "without      ",
               p.row, p.col, p2.row, p2.col);
        vterm_free(vt);
    }
    return 0;
}
