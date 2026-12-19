/* Reproduces the "cursor keeps disappearing" report by running the real pieces
 * ptx runs at runtime, not a one-shot replay:
 *
 *   - the real PTY reader thread (terminal_start_reader) over a real PTY;
 *   - the real main-loop logic from src/main.c (idle/busy, ?2026 pause,
 *     render on dirty and on blink flip);
 *   - the real render_terminal_cells() into a hidden window.
 *
 * A feeder thread writes opencode's captured stream to the PTY a few frames
 * at a time, like a running TUI. Over ~3 s we sample the cursor cell after
 * each presented frame and report how often the cursor was actually visible.
 *
 * If the cursor blinks, roughly half the samples should show it. If it
 * "disappears", almost none will.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#define _GNU_SOURCE   /* posix_openpt / grantpt / unlockpt / ptsname */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <pty.h>
#else
#include <util.h>
#endif
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "app.h"
#include "buffer.h"
#include "ptx.h"
#include "render.h"
#include "scp.h"
#include "serial.h"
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

/* Mirrors the presented frame into a CPU surface. */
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

/* ---- PTY feeding --------------------------------------------------- */

typedef struct {
    int         master;
    char       *stream;
    size_t      len;
    size_t      pos;
    TerminalApp *app;
    volatile int done;
} Feeder;

static int feeder_worker(void *data) {
    Feeder *f = data;
    /* Write the stream in frame-sized pieces, pacing it like a TUI so the main
     * loop gets to render between frames (which is where the bug shows). */
    while (f->pos < f->len) {
        size_t chunk = 400;
        if (chunk > f->len - f->pos) chunk = f->len - f->pos;
        ssize_t w = write(f->master, f->stream + f->pos, chunk);
        if (w <= 0) break;
        f->pos += (size_t)w;
        ptx_usleep(8000);   /* ~8 ms per chunk: a live frame cadence */
    }
    f->done = 1;
    return 0;
}

int main(int argc, char **argv) {
    const int rows = 24, cols = 80, gw = 8, gh = 16;
    const int w = cols * gw, h = rows * gh;

    (void)argc; (void)argv;
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    PtxError *error = NULL;
    PtxApplication *ptx_app = ptx_application_new("org.ptx.LiveLoop",
                                                  PTX_APPLICATION_FLAGS_NONE,
                                                  &error);
    if (!ptx_app) { fprintf(stderr, "app: %s\n", ptx_error_get_message(error)); return 2; }
    PtxWindow window = { "probe", w, h };
    if (!ptx_application_add_window(ptx_app, &window, &error)) return 2;
    void *font = ptx_font_new("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
                              FONT_SIZE, &error);
    if (!font) { fprintf(stderr, "font: %s\n", ptx_error_get_message(error)); return 2; }

    /* Load the stream. */
    FILE *fh = fopen("build/opencode-raw.bin", "rb");
    if (!fh) { fprintf(stderr, "missing build/opencode-raw.bin\n"); return 2; }
    fseek(fh, 0, SEEK_END);
    long n = ftell(fh);
    fseek(fh, 0, SEEK_SET);
    char *stream = malloc((size_t)n);
    if (fread(stream, 1, (size_t)n, fh) != (size_t)n) return 2;
    fclose(fh);

    /* Open a PTY, put the slave in raw mode, attach the real reader thread. */
    int master, fd = posix_openpt(O_RDWR | O_NOCTTY);
    grantpt(fd); unlockpt(fd);
    const char *slave = ptsname(fd);
    master = fd;
    int slave_fd = ptx_io_open(slave, NULL);
    PtxSerialConfig raw = { PTX_SERIAL_BAUD_115200, 0, 1, 8, false };
    ptx_serial_configure(slave_fd, &raw, NULL);
    ptx_io_set_nonblocking(slave_fd);

    TerminalApp app;
    app_init(&app, ptx_app, rows, cols, font);
    app.pty_master = slave_fd;
    app.main_context = ptx_main_context_new(ptx_app);
    app.read_thread = terminal_start_reader(&app);
    ptx_main_context_timeout_add(app.main_context, 500, blink_tick, &app);

    Feeder feeder = { master, stream, (size_t)n, 0, &app, 0 };
    PtxThread *ft = ptx_thread_new("feeder", feeder_worker, &feeder);

    /* Run the real main-loop logic for ~3 s, sampling the cursor cell at the
     * cursor position after each render. */
    VTermPos cur = { 0, 0 };
    int frames = 0, cursor_shown = 0, hidden_frames = 0;
    int64_t end = ptx_get_monotonic_time() + 3000000;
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
            ptx_mutex_unlock(app.vterm_lock);
            PtxScene *scene = NULL;
            SDL_Surface *s = snapshot(ptx_app, w, h, &scene);
            if (s) {
                /* Cursor is a translucent white box on the whole cell; sample
                 * the cell interior against the background (0x1e-ish). */
                int x = cur.col * gw + gw / 2, y = cur.row * gh + gh / 2;
                if (px(s, x, y) >= 0x80) cursor_shown++;
                else hidden_frames++;
            }
            ptx_scene_free(scene);
        }
    }

    app.running = false;
    if (ft) ptx_thread_join(ft);
    terminal_free(&app);

    printf("live loop over opencode stream: %d frames, cursor visible in %d "
           "(%.0f%%), hidden in %d; cursor_visible now %d\n",
           frames, cursor_shown,
           frames ? 100.0 * cursor_shown / frames : 0.0, hidden_frames,
           ptx_atomic_int_get(&app.cursor_visible));

    free(stream);
    app.font = NULL;
    buffer_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);
    ptx_font_free(font);
    ptx_application_unref(ptx_app);
    close(master);
    return 0;
}
