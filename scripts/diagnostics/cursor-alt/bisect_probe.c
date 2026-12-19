/* Bisects opencode's startup stream to find what moves the cursor (or the
 * saved cursor) before it enters the alternate screen. Reproduces the "next
 * shell prompt appears at row 0 over the old scrollback" symptom.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vterm.h>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "build/opencode-raw.bin";
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 2; }
    static char data[1 << 20];
    size_t n = fread(data, 1, sizeof(data), f);
    fclose(f);

    long alt = -1;
    for (size_t i = 0; i + 7 <= n; i++)
        if (memcmp(data + i, "\x1b[?1049h", 8) == 0) { alt = (long)i + 8; break; }

    VTerm *vt = vterm_new(24, 80);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(vts, 1);
    vterm_screen_reset(vts, 1);

    /* Shell: scroll output, prompt at the bottom. */
    for (int i = 0; i < 40; i++) {
        char line[64];
        int len = snprintf(line, sizeof(line), "shell output line %d\r\n", i);
        vterm_input_write(vt, line, (size_t)len);
    }
    vterm_input_write(vt, "PROMPT$ ", 8);
    VTermPos p;
    vterm_state_get_cursorpos(vterm_obtain_state(vt), &p);
    printf("before stream:            row=%d col=%d\n", p.row, p.col);

    /* Feed opencode's bytes one short chunk at a time and report every
     * cursor change. */
    VTermPos last = p;
    for (long i = 0; i < alt && i < (long)n; i++) {
        vterm_input_write(vt, data + i, 1);
        vterm_state_get_cursorpos(vterm_obtain_state(vt), &p);
        if (p.row != last.row || p.col != last.col) {
            long lo = i > 20 ? i - 20 : 0;
            printf("cursor -> (%d,%d) at byte %ld after [%.40s]\n", p.row, p.col,
                   i, data + lo);
            last = p;
        }
    }
    printf("at 1049h:                 row=%d col=%d\n", p.row, p.col);
    /* Now leave the alt screen. */
    long after = -1;
    for (size_t i = (size_t)(alt < 0 ? 0 : alt); i + 7 <= n; i++)
        if (memcmp(data + i, "\x1b[?1049l", 8) == 0) { after = (long)i + 8; break; }
    if (after > 0) {
        vterm_input_write(vt, data + alt, (size_t)(after - alt));
        vterm_input_write(vt, data + after, n - (size_t)after);
        vterm_state_get_cursorpos(vterm_obtain_state(vt), &p);
        printf("after 1049l:              row=%d col=%d\n", p.row, p.col);
    }
    vterm_free(vt);
    return 0;
}
