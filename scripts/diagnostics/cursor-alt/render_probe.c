/* End-to-end render probe for the two reported symptoms.
 *
 * Builds the same TerminalApp the real ptx builds (libvterm with altscreen,
 * the scrollback callbacks, the viewport adjustment), replays a full-screen
 * TUI's byte stream through it exactly as the PTY reader does, and then:
 *
 *   1. Cursor blink: renders a frame and inspects the pixels of the cursor
 *      cell in both blink phases. Reports whether ptx draws a cursor while
 *      the TUI has hidden it (DECTCEM ?25l).
 *
 *   2. Screen after quit: renders after the TUI leaves the alternate screen
 *      and reports which rows ptx paints with TUI content.
 *
 * Runs on SDL's dummy video driver. No X, no Wayland: this is a pure CPU
 * rendering exercise.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "app.h"
#include "buffer.h"
#include "ptx.h"
#include "render.h"
#include "scp.h"
#include "terminal.h"

/* The pieces of render.c this probe needs are static; the probe re-renders
 * through the public snapshot API instead, mirroring draw_cells()'s cell
 * walk. That keeps the probe independent of render.c internals while still
 * exercising buffer.c / cell.c / libvterm, which is where the state lives. */

static void app_init(TerminalApp *app, int rows, int cols) {
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->pty_master = -1;
    app->shell_pid = -1;
    app->rows = rows;
    app->cols = cols;
    app->scrollback_limit = MAX_SCROLLBACK;
    app->glyph_w = 8;
    app->glyph_h = 16;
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

static void app_free(TerminalApp *app) {
    buffer_free(app);
    vterm_free(app->vterm);
    ptx_mutex_free(app->vterm_lock);
}

/* The TUI's byte stream, captured with capture.py. */
static char *load_stream(const char *path, long *size_out) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return NULL; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = malloc((size_t)n + 1);
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(data);
        return NULL;
    }
    fclose(f);
    data[n] = '\0';
    *size_out = n;
    return data;
}

/* Render one frame the way render_terminal_cells() does and return the CPU
 * surface so pixels can be sampled. `blink_on` selects the cursor phase. */
static SDL_Surface *render_frame(TerminalApp *app, bool blink_on,
                                 PtxScene **scene_out) {
    PtxError *error = NULL;
    PtxScene *scene = ptx_scene_cpu_new(app->cols * app->glyph_w,
                                        app->rows * app->glyph_h, &error);
    if (!scene) {
        fprintf(stderr, "scene: %s\n", error ? ptx_error_get_message(error)
                                             : "?");
        return NULL;
    }

    PtxColor bg = { 30 / 255.0f, 30 / 255.0f, 30 / 255.0f, 1.0f };
    PtxRect all = PTX_RECT_INIT(0, 0, (float)(app->cols * app->glyph_w),
                                (float)(app->rows * app->glyph_h));
    ptx_snapshot_append_color(scene, &bg, &all);

    /* Cells (draw_cells()). */
    int start = app->sb.len - viewport_offset(app);
    if (start < 0) start = 0;
    PtxColor fg = { 240 / 255.0f, 240 / 255.0f, 240 / 255.0f, 1.0f };
    for (int row = 0; row < app->rows; row++) {
        for (int col = 0; col < app->cols; col++) {
            SbCell cell;
            if (!combined_get_cell(app, start + row, col, &cell)) continue;
            if (cell.flags & F_BG) {
                PtxColor c;
                ptx_color_from_rgba8(&c, cell.bg_r, cell.bg_g, cell.bg_b, 255);
                PtxRect r = PTX_RECT_INIT((float)(col * app->glyph_w),
                                          (float)(row * app->glyph_h),
                                          (float)app->glyph_w,
                                          (float)app->glyph_h);
                ptx_snapshot_append_color(scene, &c, &r);
            }
            if (cell.chars[0] == 0 || cell.width == 0) continue;
            char payload[8] = { (char)(cell.chars[0] & 0x7f), 0 };
            PtxLayout *layout = ptx_text_get_layout(payload, 1, app->font);
            if (!layout) continue;
            ptx_snapshot_append_colored_text(scene, layout, &fg,
                                             (float)(col * app->glyph_w),
                                             (float)(row * app->glyph_h),
                                             NULL, NULL);
            ptx_layout_free(layout);
        }
    }

    /* Cursor (draw_cursor()): a translucent white box, only when the view is
     * at the live screen, the blink phase is on, and the application wants a
     * cursor (DECTCEM). */
    if (ptx_atomic_int_get(&app->cursor_visible) &&
        viewport_offset(app) == 0 && blink_on) {
        VTermPos cur;
        ptx_mutex_lock(app->vterm_lock);
        vterm_state_get_cursorpos(vterm_obtain_state(app->vterm), &cur);
        ptx_mutex_unlock(app->vterm_lock);
        if (cur.row >= 0 && cur.row < app->rows &&
            cur.col >= 0 && cur.col < app->cols) {
            PtxColor c = { 1.0f, 1.0f, 1.0f, 140 / 255.0f };
            PtxRect r = PTX_RECT_INIT((float)(cur.col * app->glyph_w),
                                      (float)(cur.row * app->glyph_h),
                                      (float)app->glyph_w,
                                      (float)app->glyph_h);
            ptx_snapshot_append_color(scene, &c, &r);
        }
    }

    if (scene_out) *scene_out = scene;
    return ptx_scene_get_pixels(scene, NULL, NULL);
}

static Uint32 pixel(SDL_Surface *s, int x, int y) {
    Uint8 r, g, b, a;
    SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
    return ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}

/* Whether the cursor cell differs between the two blink phases, i.e. whether
 * a cursor was drawn. Comparing phases ignores whatever text the cell already
 * holds, so it cannot be fooled by bright content. */
static bool cell_shows_cursor(SDL_Surface *on, SDL_Surface *off,
                              TerminalApp *app, int row, int col) {
    int x0 = col * app->glyph_w, y0 = row * app->glyph_h;
    for (int y = y0; y < y0 + app->glyph_h - 1; y++)
        for (int x = x0; x < x0 + app->glyph_w - 1; x++)
            if (pixel(on, x, y) != pixel(off, x, y)) return true;
    return false;
}

int main(int argc, char **argv) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    PtxError *error = NULL;
    /* Headless: SDL's dummy video driver, which still creates a software
     * renderer, so text shaping and CPU scenes work without X or Wayland. */
    PtxApplication *ptx_app = ptx_application_new("org.ptx.Probe",
                                                  PTX_APPLICATION_FLAGS_NONE,
                                                  &error);
    if (!ptx_app) {
        fprintf(stderr, "app: %s\n", ptx_error_get_message(error));
        return 2;
    }
    PtxWindow window = { "probe", 640, 400 };
    if (!ptx_application_add_window(ptx_app, &window, &error)) {
        fprintf(stderr, "window: %s\n", ptx_error_get_message(error));
        return 2;
    }

    TerminalApp app;
    app_init(&app, 24, 80);
    /* Same font ptx prefers on Linux. */
    app.font = ptx_font_new("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
                            FONT_SIZE * 2, &error);   /* bigger: easier checks */
    if (!app.font) {
        fprintf(stderr, "font: %s\n",
                error ? ptx_error_get_message(error) : SDL_GetError());
        return 2;
    }

    const char *stream_path = argc > 1 ? argv[1] : "build/opencode-raw.bin";
    long n = 0;
    char *stream = load_stream(stream_path, &n);
    if (!stream) return 2;

    /* Feed the stream the way the PTY reader thread does, including the
     * normaliser and the DECTCEM flag the reader's callbacks maintain. */
    {
        PtxScpRewriter rw;
        ptx_scp_init(&rw);
        size_t rn = ptx_scp_rewrite(&rw, stream, (size_t)n, stream, (size_t)n, NULL);

        /* Final DECTCEM state: last ?25h/l in the stream wins (what the
         * reader's settermprop callback would leave in app->cursor_visible). */
        int visible = 1;
        for (size_t i = 0; i + 5 <= rn; i++)
            if (memcmp(stream + i, "\x1b[?25", 5) == 0 && i + 5 < rn)
                visible = stream[i + 5] == 'h';
        app.cursor_visible = visible;

        ptx_mutex_lock(app.vterm_lock);
        vterm_input_write(app.vterm, stream, rn);
        ptx_mutex_unlock(app.vterm_lock);
    }

    /* Where is the cursor, and is the app on the alternate screen? */
    VTermPos cur;
    vterm_state_get_cursorpos(vterm_obtain_state(app.vterm), &cur);
    printf("after TUI stream: cursor row=%d col=%d  scrollback lines=%d\n",
           cur.row, cur.col, app.sb.len);

    /* Bug 1: does ptx draw a cursor when the application wants one? Render
     * the cursor cell in both blink phases; only a drawn cursor differs. */
    PtxScene *s_on = NULL, *s_off = NULL;
    SDL_Surface *on = render_frame(&app, true, &s_on);
    SDL_Surface *off = render_frame(&app, false, &s_off);
    if (!on || !off) return 2;
    bool cur_on = cell_shows_cursor(on, off, &app, cur.row, cur.col);
    bool expect = app.cursor_visible != 0;
    printf("render_probe: cursor_visible=%d, cursor drawn=%s (want %s)\n",
           app.cursor_visible, cur_on ? "yes" : "no", expect ? "yes" : "no");
    ptx_scene_free(s_on);
    ptx_scene_free(s_off);

    /* Bug 2: the TUI left the alternate screen at the very end of the
     * stream. Replay only the part before it, then the part after, and
     * render what ptx shows once the shell is back. */
    char *quit = NULL;
    for (long i = 0; i + 5 <= n; i++)
        if (memcmp(stream + i, "1049l", 5) == 0) { quit = stream + i + 5; break; }
    if (quit) {
        TerminalApp app2;
        app_init(&app2, 24, 80);
        app2.font = app.font;
        ptx_mutex_lock(app2.vterm_lock);
        vterm_input_write(app2.vterm, stream, (size_t)(quit - stream));
        vterm_input_write(app2.vterm, quit, (size_t)(n - (quit - stream)));
        ptx_mutex_unlock(app2.vterm_lock);

        PtxScene *s2 = NULL;
        SDL_Surface *surf2 = render_frame(&app2, false, &s2);
        (void)surf2;
        int tui_rows = 0;
        for (int r = 0; r < app2.rows; r++) {
            char line[256];
            int lc = 0;
            for (int c = 0; c < app2.cols; c++) {
                SbCell cell;
                if (!combined_get_cell(&app2, r, c, &cell)) continue;
                char ch = cell.chars[0] && cell.width
                              ? (char)(cell.chars[0] & 0x7f) : ' ';
                line[lc++] = ch;
            }
            line[lc] = '\0';
            bool has = false;
            for (int c = 0; c < app2.cols; c++) {
                SbCell cell;
                if (!combined_get_cell(&app2, r, c, &cell)) continue;
                if (cell.chars[0] && cell.chars[0] != ' ' && cell.chars[0] != 0x7f) {
                    has = true;
                    break;
                }
            }
            if (has) tui_rows++;
            printf("  row %d: [%s]%s\n", r, line, has ? "  <-- content" : "");
        }
        printf("BUG 2 screen after quit: rows with TUI content = %d\n",
               tui_rows);
        ptx_scene_free(s2);
        app2.font = NULL;
        app_free(&app2);
    } else {
        printf("no 1049l in the stream; cannot test the quit path\n");
    }

    free(stream);
    app.font = NULL;
    app_free(&app);
    ptx_application_unref(ptx_app);
    return 0;
}
