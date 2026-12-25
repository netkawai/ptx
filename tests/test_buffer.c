/*
 * Scrollback pop regression test.
 *
 * When a larger window resize makes libvterm pop scrollback lines back into
 * new screen rows, buffer_pop_line() must mark absent fg/bg colours as
 * default rather than leaving zeroed RGB black. Otherwise the reflowed rows
 * are rendered as a solid black rectangle (and their text is black too).
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "app.h"
#include "buffer.h"
#include "cell.h"
#include "ptx.h"

static int cb_sb_pushline(int cols, const VTermScreenCell *cells, void *user) {
    buffer_push_line(user, cols, cells);
    return 1;
}

static int cb_sb_popline(int cols, VTermScreenCell *cells, void *user) {
    return buffer_pop_line(user, cols, cells) ? 1 : 0;
}

static int cb_sb_clear(void *user) {
    buffer_clear(user);
    return 1;
}

int main(void) {
    TerminalApp app = { 0 };
    app.rows = 4;
    app.cols = 20;
    app.scrollback_limit = 100;
    app.vterm = vterm_new(app.rows, app.cols);
    assert(app.vterm != NULL);
    vterm_set_utf8(app.vterm, 1);
    app.vts = vterm_obtain_screen(app.vterm);
    assert(app.vts != NULL);
    VTermScreenCallbacks callbacks = {
        .sb_pushline = cb_sb_pushline,
        .sb_popline  = cb_sb_popline,
        .sb_clear    = cb_sb_clear,
    };
    vterm_screen_set_callbacks(app.vts, &callbacks, &app);
    vterm_screen_enable_altscreen(app.vts, 1);
    vterm_screen_reset(app.vts, 1);
    buffer_init(&app);

    /* More lines than the 4-row screen: pushes plain default-colour lines
     * into the scrollback ring. */
    for (int i = 0; i < 10; i++)
        vterm_input_write(app.vterm, "line\r\n", 6);
    assert(app.sb.len > 0);

    VTermScreenCell cells[20];
    memset(cells, 0xAA, sizeof(cells));
    assert(buffer_pop_line(&app, 20, cells));

    int text_cells = 0;
    for (int i = 0; i < 20; i++) {
        assert(VTERM_COLOR_IS_DEFAULT_FG(&cells[i].fg));
        assert(VTERM_COLOR_IS_DEFAULT_BG(&cells[i].bg));
        SbCell sc;
        cell_from_screen(&app, &sc, &cells[i]);
        assert((sc.flags & (F_FG | F_BG)) == 0);
        if (cells[i].chars[0] != 0) text_cells++;
    }
    assert(text_cells > 0);

    buffer_free(&app);
    vterm_free(app.vterm);
    puts("test_buffer: all ok");
    return 0;
}
