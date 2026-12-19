/* Replicates ptx's combined-view indexing (scrollback lines, then the live
 * screen at row index - sb_len) around an alternate-screen TUI session, and
 * checks whether the rows ptx renders match the rows libvterm restores after
 * the TUI quits (RM 1049).
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <string.h>

#include <vterm.h>

static int sb_len;          /* number of pushed lines ptx would keep */
static int phantom;         /* cursor was on frame -1 of an earlier session */

static void put(VTerm *vt, const char *s) {
    vterm_input_write(vt, s, strlen(s));
}

static void screen_row(VTermScreen *vts, int row, int cols, char *buf) {
    int n = 0;
    for (int c = 0; c < cols; c++) {
        VTermPos p = { row, c };
        VTermScreenCell cell;
        vterm_screen_get_cell(vts, p, &cell);
        buf[n++] = (cell.chars[0] && cell.width) ? (char)cell.chars[0] : ' ';
    }
    while (n > 0 && buf[n - 1] == ' ') n--;
    buf[n] = '\0';
}

static void dump_screen(VTermScreen *vts, int rows, int cols, const char *label) {
    printf("%s\n", label);
    for (int r = 0; r < rows; r++) {
        char buf[256];
        screen_row(vts, r, cols, buf);
        printf("  row %d: [%s]\n", r, buf);
    }
}

/* ptx renders rows [sb_len - offset, sb_len - offset + rows), reading
 * scrollback for index < sb_len and the live screen after it. Here we only
 * model the second cell source, so rows past sb_len show the live screen. */
static void dump_split(VTermScreen *vts, int rows, int cols, const char *label) {
    printf("%s (sb_len=%d)\n", label, sb_len);
    for (int r = 0; r < rows; r++) {
        int live_row = r - sb_len;
        char buf[256];
        if (live_row < 0) {
            snprintf(buf, sizeof(buf), "<scrollback line>");
        } else if (live_row >= rows) {
            snprintf(buf, sizeof(buf), "<past the bottom of the screen>");
        } else {
            screen_row(vts, live_row, cols, buf);
        }
        printf("  viewport row %d (live screen row %d): [%s]\n", r, live_row, buf);
    }
}

int main(void) {
    const int rows = 6, cols = 40;
    VTerm *vt = vterm_new(rows, cols);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(vts, 1);
    vterm_screen_reset(vts, 1);

    /* A fresh terminal where the shell has printed nothing yet. */
    dump_split(vts, rows, cols, "fresh ptx, no output:");

    /* Session 1: a few lines of shell output (not enough to scroll). */
    put(vt, "hello\r\nworld\r\n");
    dump_split(vts, rows, cols, "after 2 lines of shell output:");

    /* A TUI starts and quits without scrolling the shell's history. */
    put(vt, "\x1b[?1049h\x1b[?25l\x1b[2J\x1b[H");
    put(vt, "TUI-TITLE\r\nTUI-BODY");
    put(vt, "\x1b[?1049l\x1b[?25h");
    dump_screen(vts, rows, cols, "live screen after TUI quit:");
    dump_split(vts, rows, cols, "what ptx renders after TUI quit:");

    (void)phantom;
    vterm_free(vt);
    return 0;
}
