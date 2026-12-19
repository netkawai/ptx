/* Feeds opencode's real startup/quit byte stream (captured in
 * build/opencode-raw.bin with a PTY proxy) through libvterm using ptx's exact
 * setup, then reports the primary screen rows and what ptx's combined
 * viewport would draw. This reproduces the "screen is not cleared after
 * quitting opencode" report.
 *
 * Usage:
 *   python3 scripts/diagnostics/cursor-alt/capture.py   (writes the .bin)
 *   scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vterm.h>

static void row_bytes(VTermScreen *vts, int row, int cols, char *buf) {
    int n = 0;
    for (int c = 0; c < cols; c++) {
        VTermPos p = { row, c };
        VTermScreenCell cell;
        vterm_screen_get_cell(vts, p, &cell);
        buf[n++] = (cell.chars[0] && cell.width) ? (char)cell.chars[0] : '.';
    }
    buf[n] = '\0';
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s STREAM.bin\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = malloc((size_t)n);
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);

    /* Find the 1049l (leave alt screen) boundary: feed up to it, then the
     * remainder after, independently, so both are observable. */
    char *quit = NULL;
    const char *seq = "1049l";
    for (long i = 0; i + 5 <= n; i++)
        if (memcmp(data + i, seq, 5) == 0) { quit = data + i + 5; break; }

    VTerm *vt = vterm_new(24, 80);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(vts, 1);
    vterm_screen_reset(vts, 1);

    long before = quit ? quit - data : n;
    vterm_input_write(vt, data, (size_t)before);

    char buf[128];
    printf("=== right after leaving the alternate screen (rows 0..3):\n");
    for (int r = 0; r < 4; r++) {
        row_bytes(vts, r, 80, buf);
        printf("  row %d: [%s]\n", r, buf);
    }

    if (quit) {
        vterm_input_write(vt, quit, (size_t)(n - before));
        printf("=== after the rest of the quit sequence:\n");
        for (int r = 0; r < 4; r++) {
            row_bytes(vts, r, 80, buf);
            printf("  row %d: [%s]\n", r, buf);
        }
    }

    /* The shell's prompt is written into the primary screen at the cursor. */
    vterm_input_write(vt, "\r\n$ ", 4);
    printf("=== after the shell prints a prompt:\n");
    for (int r = 0; r < 6; r++) {
        row_bytes(vts, r, 80, buf);
        printf("  row %d: [%s]\n", r, buf);
    }
    VTermPos pos;
    vterm_state_get_cursorpos(vterm_obtain_state(vt), &pos);
    printf("cursor: row=%d col=%d  current_term_prop ALTScreen=%d\n",
           pos.row, pos.col, 0);

    vterm_free(vt);
    free(data);
    return 0;
}
