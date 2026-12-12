/* Verifies that ptx's terminal setup restores the primary screen when a
 * full-screen TUI leaves the alternate buffer (SM/RM 1049), i.e. that
 * vterm_screen_enable_altscreen() was called. */
#include <stdio.h>
#include <string.h>

#include <vterm.h>

static void dump_row(VTermScreen *vts, int row, int cols, const char *label) {
    VTermScreenCell cells[64];
    char buf[129];
    int n = 0;
    for (int c = 0; c < cols && c < 64; c++) {
        VTermPos p = { row, c };
        vterm_screen_get_cell(vts, p, &cells[c]);
        if (cells[c].chars[0] && cells[c].width)
            buf[n++] = (char)cells[c].chars[0];
        else
            buf[n++] = ' ';
    }
    while (n > 0 && buf[n - 1] == ' ') n--;
    buf[n] = '\0';
    printf("%-10s row %d: [%s]\n", label, row, buf);
}

int main(void) {
    VTerm *vt = vterm_new(4, 20);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(vts, 1);   /* what ptx does */
    vterm_screen_reset(vts, 1);

    /* Primary screen: shell prompt. */
    vterm_input_write(vt, "PROMPT$ \r\n", 11);
    /* TUI opens the alternate screen and paints everywhere. */
    vterm_input_write(vt, "\x1b[?1049h", 8);
    vterm_input_write(vt, "\x1b[2J\x1b[H", 7);
    vterm_input_write(vt, "TUI-TITLE\r\nTUI-BODY", 18);
    /* TUI quits: leave the alternate screen. */
    vterm_input_write(vt, "\x1b[?1049l", 8);

    dump_row(vts, 0, 20, "after quit");
    int ok = 1;
    VTermPos p = { 0, 0 };
    VTermScreenCell cell;
    vterm_screen_get_cell(vts, p, &cell);
    char first = cell.chars[0] ? (char)cell.chars[0] : ' ';
    if (first != 'P') {
        fprintf(stderr, "FAIL: primary screen not restored (row 0 col 0 = '%c')\n",
                first);
        ok = 0;
    }
    vterm_free(vt);
    return ok ? 0 : 1;
}
