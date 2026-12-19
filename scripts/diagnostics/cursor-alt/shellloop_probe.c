/* Reproduces the plain-shell "cursor disappears" report: a real interactive
 * shell (bash) behind the real ptx pipeline (PTY reader thread + the main-loop
 * logic from src/main.c + render_terminal_cells()).
 *
 * No TUI, no ?25l, no ?2026 -- just a shell printing a prompt and echoing
 * typed text. We then sit idle and sample the cursor cell across ~3 s of blink.
 *
 * If the cursor blinks, ~half the idle samples show it. If it "disappears",
 * almost none do.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <pty.h>
#else
#include <util.h>
#endif
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "app.h"
#include "buffer.h"
#include "config.h"
#include "ptx.h"
#include "render.h"
#include "terminal.h"

static void app_init(TerminalApp *app, PtxApplication *ptx_app, int rows,
                     int cols, void *font) {
    memset(app, 0, sizeof(*app));
    app->application = ptx_app;
    app->font = font;
    app->running = true;
    app->cursor_visible = 1;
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

static Uint32 px(SDL_Surface *s, int x, int y) {
    Uint8 r, g, b, a;
    SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
    return ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}

static SDL_Surface *snapshot(PtxApplication *ptx_app, int w, int h,
                             PtxScene **scene_out) {
    PtxError *error = NULL;
    PtxScene *scene = ptx_renderer_new_cpu_target(ptx_app, w, h, &error);
    if (!scene) return NULL;
    if (scene_out) *scene_out = scene;
    return ptx_scene_get_pixels(scene, NULL, NULL);
}

/* Same tick as main.c: request a redraw so the blink advances while idle. */
static bool blink_tick(void *user_data) {
    TerminalApp *app = user_data;
    if (ptx_atomic_int_get(&app->cursor_visible) && viewport_offset(app) == 0)
        app_mark_dirty(app);
    return true;
}

int main(void) {
    const int rows = 24, cols = 80, gw = 8, gh = 16;
    const int w = cols * gw, h = rows * gh;

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    PtxError *error = NULL;
    PtxApplication *ptx_app = ptx_application_new("org.ptx.ShellLoop",
                                                  PTX_APPLICATION_FLAGS_NONE,
                                                  &error);
    if (!ptx_app) { fprintf(stderr, "app: %s\n", ptx_error_get_message(error)); return 2; }
    PtxWindow window = { "probe", w, h };
    if (!ptx_application_add_window(ptx_app, &window, &error)) return 2;
    void *font = ptx_font_new("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
                              FONT_SIZE, &error);
    if (!font) { fprintf(stderr, "font: %s\n", ptx_error_get_message(error)); return 2; }

    TerminalApp app;
    app_init(&app, ptx_app, rows, cols, font);

    /* Spawn a real bash over a PTY exactly as terminal_spawn() does. */
    if (!terminal_spawn(&app)) { fprintf(stderr, "spawn failed\n"); return 2; }
    app.main_context = ptx_main_context_new(ptx_app);
    /* Mirror main.c: the blink is driven by a timer, not by a render. */
    ptx_main_context_timeout_add(app.main_context, 500, blink_tick, &app);

    /* Let the shell print its prompt. */
    int64_t settle = ptx_get_monotonic_time() + 500000;
    while (ptx_get_monotonic_time() < settle) {
        ptx_main_context_iteration(app.main_context, true, 4);
        if (app_take_dirty(&app)) render_terminal_cells(&app);
    }

    /* Sit idle and sample the cursor cell after every render for ~3 s. We
     * deliberately send no input, so the only reason to redraw is the blink
     * and the shell's occasional prompt. */
    VTermPos cur = { 0, 0 };
    int frames = 0, cursor_shown = 0, cursor_hidden = 0;
    int64_t end = ptx_get_monotonic_time() + 3000000;
    int last_state = -1, transitions = 0;
    while (ptx_get_monotonic_time() < end) {
        ptx_main_context_iteration(app.main_context, true, 4);

        bool pause = ptx_atomic_int_get(&app.sync_active) != 0;
        if (pause && ptx_get_monotonic_time() > app.sync_deadline_us) {
            ptx_atomic_int_set(&app.sync_active, 0);
            pause = false;
        }
        ptx_application_set_presentation_paused(ptx_app, pause);

        if (app_take_dirty(&app)) {
            render_terminal_cells(&app);
            frames++;
            ptx_mutex_lock(app.vterm_lock);
            vterm_state_get_cursorpos(vterm_obtain_state(app.vterm), &cur);
            int visible = ptx_atomic_int_get(&app.cursor_visible);
            ptx_mutex_unlock(app.vterm_lock);
            PtxScene *scene = NULL;
            SDL_Surface *s = snapshot(ptx_app, w, h, &scene);
            if (s && visible) {
                int x = cur.col * gw + gw / 2, y = cur.row * gh + gh / 2;
                int lit = px(s, x, y) >= 0x80;
                if (lit) cursor_shown++; else cursor_hidden++;
                if (last_state != -1 && lit != last_state) transitions++;
                last_state = lit;
            }
            ptx_scene_free(scene);
        }
    }

    printf("shell idle loop: %d frames, cursor visible %d / hidden %d, "
           "%d on/off transitions in 3 s, cursor_visible=%d\n",
           frames, cursor_shown, cursor_hidden, transitions,
           ptx_atomic_int_get(&app.cursor_visible));

    app.running = false;
    terminal_free(&app);
    app.font = NULL;
    ptx_main_context_free(app.main_context);
    buffer_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);
    ptx_font_free(font);
    ptx_application_unref(ptx_app);
    return 0;
}
