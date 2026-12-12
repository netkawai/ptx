#include "render.h"
#include "boxdraw.h"
#include "buffer.h"
#include "menu.h"
#include "ptx.h"
#include "scrollbar.h"
#include "selection.h"
#include "strutil.h"

/* GdkRGBA values for the terminal theme, in the 0..1 form the toolkit uses. */
static const PtxColor BACKGROUND = { 30 / 255.0f, 30 / 255.0f,
                                     30 / 255.0f, 1.0f };
static const PtxColor DEFAULT_FG = { 240 / 255.0f, 240 / 255.0f,
                                     240 / 255.0f, 1.0f };

static void draw_cursor(TerminalApp *app, PtxScene *scene, bool blink_on) {
    if (viewport_offset(app) != 0 || !blink_on) return;

    VTermPos cur;
    ptx_mutex_lock(app->vterm_lock);
    vterm_state_get_cursorpos(vterm_obtain_state(app->vterm), &cur);
    ptx_mutex_unlock(app->vterm_lock);
    if (cur.row < 0 || cur.row >= app->rows || cur.col < 0 || cur.col >= app->cols)
        return;

    PtxColor color = { 1.0f, 1.0f, 1.0f, 140 / 255.0f };
    PtxRect r = PTX_RECT_INIT((float)(cur.col * app->glyph_w),
                              (float)(cur.row * app->glyph_h),
                              (float)app->glyph_w, (float)app->glyph_h);
    ptx_snapshot_append_color(scene, &color, &r);
}

static void draw_cells(TerminalApp *app, PtxScene *scene) {
    int gw = app->glyph_w, gh = app->glyph_h;
    if (gw <= 0 || gh <= 0) return;

    int start = app->sb.len - viewport_offset(app);
    if (start < 0) start = 0;

    for (int row = 0; row < app->rows; row++) {
        int index = start + row;
        for (int col = 0; col < app->cols; col++) {
            SbCell cell;
            if (!combined_get_cell(app, index, col, &cell)) continue;

            float x = (float)(col * gw);
            float y = (float)(row * gh);

            bool has_fg = cell.flags & F_FG;
            bool has_bg = cell.flags & F_BG;
            bool rev    = cell.flags & F_REVERSE;

            PtxColor fg = DEFAULT_FG;
            PtxColor bg = BACKGROUND;
            if (has_fg) ptx_color_from_rgba8(&fg, cell.fg_r, cell.fg_g, cell.fg_b, 255);
            if (has_bg) ptx_color_from_rgba8(&bg, cell.bg_r, cell.bg_g, cell.bg_b, 255);
            if (rev) {
                PtxColor t = fg;
                fg = bg;
                bg = t;
            }

            if (has_bg || rev) {
                PtxRect r = PTX_RECT_INIT(x, y, (float)gw, (float)gh);
                ptx_snapshot_append_color(scene, &bg, &r);
            }

            if (cell_selected(app, index, col)) {
                PtxColor sel = { 80 / 255.0f, 130 / 255.0f,
                                 200 / 255.0f, 120 / 255.0f };
                PtxRect r = PTX_RECT_INIT(x, y, (float)gw, (float)gh);
                ptx_snapshot_append_color(scene, &sel, &r);
            }

            if (cell.chars[0] == 0 || cell.width == 0) continue;

            /* Box-drawing, block and braille cells are drawn as geometry so
             * they line up with the cell grid and join across cells; fonts
             * cannot guarantee either. */
            if (boxdraw_has_codepoint(cell.chars[0])) {
                boxdraw_draw(scene, cell.chars[0], x, y,
                             (float)gw, (float)gh, &fg);
                continue;
            }

            char utf8_payload[32] = {0};
            int offset = 0;
            for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; i++) {
                int n = utf8_encode(cell.chars[i], utf8_payload + offset);
                if (n <= 0) break;
                offset += n;
                if (offset >= (int)sizeof(utf8_payload) - 4) break;
            }

            PtxLayout *layout = ptx_text_get_layout(utf8_payload, offset,
                                                    app->font);
            if (layout) {
                ptx_snapshot_append_colored_text(scene, layout, &fg, x, y,
                                                 NULL, NULL);
                ptx_layout_free(layout);
            }
        }
    }
}

void render_terminal_cells(TerminalApp *app) {
    PtxScene *scene = ptx_renderer_begin(app->application);
    if (!scene)
        return;

    ptx_renderer_clear(app->application, &BACKGROUND);

    draw_cells(app, scene);

    if (app->vscrollbar)
        ptx_scrollbar_render(app->vscrollbar, scene);

    static bool blink_state = true;
    bool blink_on = (ptx_get_monotonic_time() / 500000) % 2 == 0;
    if (blink_on != blink_state) {
        blink_state = blink_on;
        app_mark_dirty(app);
    }
    draw_cursor(app, scene, blink_on);

    draw_context_menu(app, scene);

    ptx_renderer_end(app->application);
}
