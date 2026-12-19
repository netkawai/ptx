/* Realistic session: the shell has printed enough to scroll, then a
 * full-screen TUI (opencode) runs and quits, then the shell prints a prompt.
 * Replays through ptx's real buffer/viewport (via the renderer) and reports
 * what ptx shows when the TUI is gone.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "app.h"
#include "buffer.h"
#include "ptx.h"
#include "render.h"
#include "scp.h"
#include "terminal.h"

static void app_init(TerminalApp *app, PtxApplication *ptx_app, int rows,
                     int cols, void *font) {
    memset(app, 0, sizeof(*app));
    app->application = ptx_app;
    app->font = font;
    app->running = true;
    app->pty_master = -1;
    app->shell_pid = -1;
    app->rows = rows;
    app->cols = cols;
    app->glyph_w = 8;
    app->glyph_h = 16;
    app->scrollback_limit = MAX_SCROLLBACK;
    app->vterm_lock = ptx_mutex_new();
    app->vterm = vterm_new(rows, cols);
    vterm_set_utf8(app->vterm, 1);
    app->vts = vterm_obtain_screen(app->vterm);
    vterm_screen_set_callbacks(app->vts, &ptx_screen_callbacks, app);
    vterm_screen_enable_altscreen(app->vts, 1);
    vterm_screen_reset(app->vts, 1);
    buffer_init(app);
    buffer_set_viewport(app, rows);
}

static void feed(TerminalApp *app, const char *s) {
    ptx_mutex_lock(app->vterm_lock);
    vterm_input_write(app->vterm, s, strlen(s));
    ptx_mutex_unlock(app->vterm_lock);
}

static void dump_viewport(TerminalApp *app) {
    int start = app->sb.len - viewport_offset(app);
    if (start < 0) start = 0;
    printf("scrollback=%d offset=%d start=%d\n", app->sb.len,
           viewport_offset(app), start);
    for (int r = 0; r < app->rows; r++) {
        char line[128];
        int lc = 0;
        for (int c = 0; c < app->cols && c < 100; c++) {
            SbCell cell;
            if (!combined_get_cell(app, start + r, c, &cell)) { line[lc++] = '?'; continue; }
            line[lc++] = cell.chars[0] ? (char)(cell.chars[0] & 0x7f) : ' ';
        }
        while (lc > 0 && line[lc - 1] == ' ') lc--;
        line[lc] = '\0';
        printf("  %2d: [%s]\n", r, line);
    }
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    PtxError *error = NULL;
    PtxApplication *ptx_app = ptx_application_new("org.ptx.Realistic",
                                                  PTX_APPLICATION_FLAGS_NONE,
                                                  &error);
    if (!ptx_app) return 2;
    PtxWindow window = { "probe", 640, 480 };
    ptx_application_add_window(ptx_app, &window, &error);
    void *font = ptx_font_new("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
                              FONT_SIZE, &error);

    TerminalApp app;
    app_init(&app, ptx_app, 24, 80, font);

    for (int i = 0; i < 40; i++) {
        char buf[64];
        snprintf(buf, sizeof(buf), "shell output line %d\r\n", i);
        feed(&app, buf);
    }
    feed(&app, "PROMPT$ ");
    {
        VTermPos p;
        vterm_state_get_cursorpos(vterm_obtain_state(app.vterm), &p);
        printf("cursor at the shell prompt before opencode: row=%d col=%d\n",
               p.row, p.col);
    }
    printf("=== before opencode (after 40 lines of shell output):\n");
    dump_viewport(&app);

    /* opencode: enter alt, paint, quit (the captured stream minus its
     * initial query noise is enough; use the raw file). */
    FILE *f = fopen("build/opencode-raw.bin", "rb");
    if (f) {
        static char data[1 << 20];
        size_t n = fread(data, 1, sizeof(data), f);
        fclose(f);
        ptx_mutex_lock(app.vterm_lock);
        /* Drop the capture harness's trailing "^C" text: it is the PTY
         * echo, not something opencode wrote. */
        size_t len = n;
        if (len >= 2 && memcmp(data + len - 2, "^C", 2) == 0) len -= 2;
        /* Apply ptx's SCP workaround, as the reader thread does. */
        PtxScpRewriter rw;
        ptx_scp_init(&rw);
        size_t rn = ptx_scp_rewrite(&rw, data, len, data, len, NULL);
        vterm_input_write(app.vterm, data, rn);
        ptx_mutex_unlock(app.vterm_lock);
    }
    {
        VTermPos p;
        vterm_state_get_cursorpos(vterm_obtain_state(app.vterm), &p);
        printf("cursor right after the TUI's 1049l: row=%d col=%d\n", p.row,
               p.col);
    }
    printf("=== after opencode quits:\n");
    dump_viewport(&app);

    feed(&app, "PROMPT$ ");
    printf("=== after the shell prints its next prompt:\n");
    dump_viewport(&app);

    app.font = NULL;
    buffer_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);
    ptx_font_free(font);
    ptx_application_unref(ptx_app);
    return 0;
}
