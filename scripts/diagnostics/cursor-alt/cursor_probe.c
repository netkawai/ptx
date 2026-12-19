/* Investigates two ptx symptoms against libvterm alone:
 *
 *   1. Cursor blinking: does libvterm track cursor visibility separately
 *      (vterm_state_get_cursorpos() has no "visible" out-parameter), and does
 *      a TUI that hides the cursor (DECTCEM ?25l) leave ptx drawing one?
 *
 *   2. Alt screen exit: after the TUI leaves the alternate screen, does the
 *      primary screen still hold the old shell scrollback?
 *
 * Both probes mimic main.c's setup: UTF-8, altscreen enabled, reset.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <string.h>

#include <vterm.h>

static void put(VTerm *vt, const char *s) {
    vterm_input_write(vt, s, strlen(s));
}

static int row_is_blank(VTermScreen *vts, int row, int cols) {
    for (int c = 0; c < cols; c++) {
        VTermPos p = { row, c };
        VTermScreenCell cell;
        vterm_screen_get_cell(vts, p, &cell);
        if (cell.chars[0] && cell.chars[0] != ' ' && cell.width) return 0;
    }
    return 1;
}

static void dump(VTermScreen *vts, int rows, int cols, const char *label) {
    printf("%s\n", label);
    for (int r = 0; r < rows; r++) {
        char buf[128];
        int n = 0;
        for (int c = 0; c < cols && c < 120; c++) {
            VTermPos p = { r, c };
            VTermScreenCell cell;
            vterm_screen_get_cell(vts, p, &cell);
            buf[n++] = (cell.chars[0] && cell.width) ? (char)cell.chars[0] : ' ';
        }
        while (n > 0 && buf[n - 1] == ' ') n--;
        buf[n] = '\0';
        printf("  row %d: [%s]\n", r, buf);
    }
}

static VTerm *make_term(VTermScreen **out_vts, int rows, int cols) {
    VTerm *vt = vterm_new(rows, cols);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_enable_altscreen(vts, 1);
    vterm_screen_reset(vts, 1);
    *out_vts = vts;
    return vt;
}

int main(void) {
    int failures = 0;
    const int rows = 6, cols = 40;

    /* ---- 1. Cursor visibility ---------------------------------------- */
    {
        VTermScreen *vts;
        VTerm *vt = make_term(&vts, rows, cols);
        VTermState *state = vterm_obtain_state(vt);

        put(vt, "hello");
        VTermPos pos;
        vterm_state_get_cursorpos(state, &pos);
        printf("cursor after write: row=%d col=%d\n", pos.row, pos.col);

        /* ptx uses this same getter, and it returns nothing about
         * visibility: DECTCEM (?25l) is delivered only through the
         * movecursor callback's `visible` argument in libvterm. */
        put(vt, "\x1b[?25l");           /* TUI hides the cursor */
        vterm_state_get_cursorpos(state, &pos);
        printf("cursor after ?25l: row=%d col=%d (visibility only via the "
               "movecursor callback)\n", pos.row, pos.col);
        put(vt, "\x1b[?25h");
        vterm_free(vt);
    }

    /* ---- 2. Alternate screen exit ------------------------------------ */
    {
        VTermScreen *vts;
        VTerm *vt = make_term(&vts, rows, cols);

        /* Scrollback on the primary screen: more lines than fit. */
        for (int i = 0; i < rows * 3; i++)
            put(vt, "shell line\r\n");
        put(vt, "PROMPT$ ");
        dump(vts, rows, cols, "primary before TUI:");

        /* TUI runs: alternate screen, paint, hide cursor. */
        put(vt, "\x1b[?1049h\x1b[?25l\x1b[2J\x1b[H");
        put(vt, "TUI-TITLE\r\nTUI-BODY");
        dump(vts, rows, cols, "alt screen while TUI runs:");

        /* TUI quits. */
        put(vt, "\x1b[?1049l\x1b[?25h");
        dump(vts, rows, cols, "primary after quit:");

        if (!row_is_blank(vts, 0, cols) || !row_is_blank(vts, 1, cols)) {
            printf("NOTE: primary screen still holds old rows after 1049l "
                   "(no 2J from the shell)\n");
        }
        vterm_free(vt);
    }
    return failures ? 1 : 0;
}
