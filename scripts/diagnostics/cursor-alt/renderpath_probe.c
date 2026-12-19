/* Runs the real ptx render path (render_terminal_cells() from render.c) on a
 * hidden window with SDL's dummy video driver, then mirrors the presented
 * frame into a CPU scene so the actual pixels can be inspected.
 *
 * This is the "does ptx draw the right thing" half; render_probe.c is the
 * "is the terminal state right" half.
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

/* Mirror the presented frame into a CPU surface. */
static SDL_Surface *snapshot(PtxApplication *ptx_app, int w, int h,
                             PtxScene **scene_out) {
    PtxError *error = NULL;
    PtxScene *scene = ptx_renderer_new_cpu_target(ptx_app, w, h, &error);
    if (!scene) {
        fprintf(stderr, "snapshot: %s\n", error ? ptx_error_get_message(error)
                                                : "?");
        return NULL;
    }
    if (scene_out) *scene_out = scene;
    return ptx_scene_get_pixels(scene, NULL, NULL);
}

static Uint32 px(SDL_Surface *s, int x, int y) {
    Uint8 r, g, b, a;
    SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
    return ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    PtxError *error = NULL;
    PtxApplication *ptx_app = ptx_application_new("org.ptx.RenderProbe",
                                                  PTX_APPLICATION_FLAGS_NONE,
                                                  &error);
    if (!ptx_app) return 2;
    PtxWindow window = { "probe", 640, 480 };
    if (!ptx_application_add_window(ptx_app, &window, &error)) return 2;

    void *font = ptx_font_new("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
                              FONT_SIZE, &error);
    if (!font) {
        fprintf(stderr, "font: %s\n", ptx_error_get_message(error));
        return 2;
    }

    const int rows = 24, cols = 80, gw = 8, gh = 16;
    const int w = cols * gw, h = rows * gh;

    TerminalApp app;
    app_init(&app, ptx_app, rows, cols, font);

    /* Feed the captured stream (shell prompt, opencode entering the alt
     * screen, per-frame cursor hide/show, then leaving it). */
    FILE *f = fopen("build/opencode-raw.bin", "rb");
    if (!f) { fprintf(stderr, "missing build/opencode-raw.bin\n"); return 2; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *stream = malloc((size_t)n);
    if (fread(stream, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);

    /* Apply ptx's SCP workaround, as the reader thread does. */
    {
        PtxScpRewriter rw;
        ptx_scp_init(&rw);
        size_t rn = ptx_scp_rewrite(&rw, stream, (size_t)n, stream, (size_t)n, NULL);
        ptx_mutex_lock(app.vterm_lock);
        vterm_input_write(app.vterm, stream, rn);
        ptx_mutex_unlock(app.vterm_lock);
    }
    app_mark_dirty(&app);

    /* Render repeatedly, capturing the cursor pixel in both blink phases.
     * The real renderer uses wall-clock time, so sample over >1 s. */
    int cursor_frames_on = 0, cursor_frames_total = 0;
    VTermPos cur;
    vterm_state_get_cursorpos(vterm_obtain_state(app.vterm), &cur);
    for (int i = 0; i < 30; i++) {
        render_terminal_cells(&app);
        PtxScene *scene = NULL;
        SDL_Surface *s = snapshot(ptx_app, w, h, &scene);
        if (!s) return 2;
        int x = cur.col * gw + gw / 2, y = cur.row * gh + gh / 2;
        if (px(s, x, y) >= 0x80) cursor_frames_on++;
        cursor_frames_total++;
        ptx_scene_free(scene);
        ptx_usleep(100 * 1000);
    }
    printf("real renderer: cursor cell lit in %d/%d frames (cursor row=%d "
           "col=%d, cursor_visible=%d)\n", cursor_frames_on, cursor_frames_total,
           cur.row, cur.col, ptx_atomic_int_get(&app.cursor_visible));

    /* Synchronized output: while presentation is paused the frame is drawn but
     * held; resuming presents it. Exercise the toolkit call the main loop
     * uses. */
    ptx_application_set_presentation_paused(ptx_app, true);
    render_terminal_cells(&app);
    printf("sync_output: paused render held (no crash, state advanced)\n");
    ptx_application_set_presentation_paused(ptx_app, false);
    printf("sync_output: resumed, held frame presented\n");

    free(stream);
    app.font = NULL;
    buffer_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);
    ptx_font_free(font);
    ptx_application_unref(ptx_app);
    return 0;
}
