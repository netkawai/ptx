/*
 * Regression test for the "cursor does not blink / keeps disappearing" bug.
 *
 * Root cause: the blink phase was advanced *inside* render_terminal_cells(),
 * which only ran when the frame was already dirty. On an idle terminal nothing
 * set dirty, so no render happened, so the phase never flipped, so dirty was
 * never set again -- the cursor froze, and if it froze in the "off" phase it
 * looked permanently missing.
 *
 * The fix moves blink scheduling to a timer in the main loop. This test pins
 * the two properties that make that work:
 *
 *   1. cursor_blink_on() actually flips with wall time (the phase is
 *      clock-derived, so a timer can drive it);
 *   2. render_terminal_cells() does NOT re-arm the blink by itself -- drawing a
 *      frame must not be what schedules the next frame (the old deadlock).
 *
 * Runs headless on SDL's dummy driver; no PTY, no shell.
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "app.h"
#include "buffer.h"
#include "ptx.h"
#include "render.h"
#include "terminal.h"

static void app_init(TerminalApp *app, PtxApplication *ptx_app, void *font) {
    memset(app, 0, sizeof(*app));
    app->application = ptx_app;
    app->font = font;
    app->running = true;
    app->cursor_visible = 1;
    app->pty_master = -1;
    app->shell_pid = -1;
    app->rows = 6;
    app->cols = 40;
    app->glyph_w = 8;
    app->glyph_h = 16;
    app->scrollback_limit = MAX_SCROLLBACK;
    app->vterm_lock = ptx_mutex_new();
    app->vterm = vterm_new(app->rows, app->cols);
    vterm_set_utf8(app->vterm, 1);
    app->vts = vterm_obtain_screen(app->vterm);
    vterm_screen_set_callbacks(app->vts, &ptx_screen_callbacks, app);
    vterm_screen_enable_altscreen(app->vts, 1);
    vterm_screen_reset(app->vts, 1);
    buffer_init(app);
    buffer_set_viewport(app, app->rows);
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    PtxError *error = NULL;
    PtxApplication *ptx_app = ptx_application_new("org.ptx.TestBlink",
                                                  PTX_APPLICATION_FLAGS_NONE,
                                                  &error);
    assert(ptx_app != NULL);
    PtxWindow window = { "blink", 320, 96 };
    assert(ptx_application_add_window(ptx_app, &window, &error));
    static const char *const font_candidates[] = {
#if defined(__APPLE__)
        "/System/Library/Fonts/Supplemental/Courier New.ttf",
        "/System/Library/Fonts/Menlo.ttc",
        "/System/Library/Fonts/Monaco.ttf",
#else
        "/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
        "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
#endif
    };
    void *font = NULL;
    for (size_t i = 0; i < sizeof(font_candidates) / sizeof(font_candidates[0]); i++) {
        ptx_error_free(error);
        error = NULL;
        font = ptx_font_new(font_candidates[i], FONT_SIZE, &error);
        if (font) break;
    }
    ptx_error_free(error);
    error = NULL;
    assert(font != NULL);

    TerminalApp app;
    app_init(&app, ptx_app, font);

    /* 1. The phase is clock-derived and flips within one half-period. */
    bool start = cursor_blink_on();
    bool flipped = false;
    int64_t deadline = ptx_get_monotonic_time() + 1200000;   /* 1.2 s */
    while (ptx_get_monotonic_time() < deadline) {
        if (cursor_blink_on() != start) { flipped = true; break; }
        ptx_usleep(20000);
    }
    assert(flipped);
    printf("  cursor_blink_on() flips with time: ok\n");

    /* 2. Drawing a frame must not re-arm the blink (the old self-scheduling
     *    deadlock). Clear the dirty flag, render once, and require it stays
     *    clear with no input. */
    app_take_dirty(&app);                     /* start clean */
    render_terminal_cells(&app);
    for (int i = 0; i < 100; i++) ptx_usleep(1000);   /* 100 ms, << half-period */
    assert(app_take_dirty(&app) == false);
    printf("  render does not self-schedule a blink: ok\n");

    app.font = NULL;
    buffer_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);
    ptx_font_free(font);
    ptx_application_unref(ptx_app);
    printf("test_blink: all ok\n");
    return 0;
}
