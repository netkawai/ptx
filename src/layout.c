#include "layout.h"
#include "buffer.h"
#include "ptx.h"
#include "scrollbar.h"
#include "title.h"

void layout_init(TerminalApp *app) {
    app->vscrollbar = ptx_scrollbar_new(PTX_ORIENTATION_VERTICAL,
                                        app->vadjustment);
    if (app->vscrollbar) {
        ptx_range_set_increments(&app->vscrollbar->range, 1.0, 1.0);
        /* `value` counts lines scrolled *up* from the live screen, so the
         * live view (value 0) belongs at the bottom of the trough and the
         * oldest history at the top: the conventional terminal scrollbar. */
        ptx_range_set_inverted(&app->vscrollbar->range, true);
    }
}

void layout_free(TerminalApp *app) {
    ptx_scrollbar_free(app->vscrollbar);
    app->vscrollbar = NULL;
}

void layout_apply_initial_size(TerminalApp *app, int cols, int rows) {
    if (!app) return;
    int gw = app->glyph_w > 0 ? app->glyph_w : 1;
    int gh = app->glyph_h > 0 ? app->glyph_h : 1;
    int w = cols * gw + SCROLLBAR_W;
    int h = rows * gh;

    int usable_w = 0, usable_h = 0;
    ptx_application_get_usable_size(app->application, &usable_w, &usable_h);
    if (usable_w > 0 && w > usable_w) w = usable_w;
    if (usable_h > 0 && h > usable_h) h = usable_h;
    if (w < 1) w = 1;
    if (h < 1) h = 1;

    ptx_application_resize(app->application, w, h);
}

void recompute_layout(TerminalApp *app, int w, int h) {
    app->win_w = w;
    app->win_h = h;

    int usable = w - SCROLLBAR_W;
    if (usable < 1) usable = 1;

    int cols = app->glyph_w > 0 ? usable / app->glyph_w : 80;
    int rows = app->glyph_h > 0 ? h / app->glyph_h : 24;
    if (cols < 20) cols = 20;
    if (rows < 5)  rows = 5;

    app->cols = cols;
    app->rows = rows;
    terminal_title_update(app);

    ptx_mutex_lock(app->vterm_lock);
    vterm_set_size(app->vterm, rows, cols);
    ptx_mutex_unlock(app->vterm_lock);

    ptx_pty_resize(app->pty, rows, cols, w, h);

    /* The scrollbar lives in the right gutter; `page_size` is the number of
     * rows on screen, so the slider covers exactly the visible portion. */
    buffer_set_viewport(app, rows);
    if (app->vscrollbar) {
        ptx_range_set_increments(&app->vscrollbar->range, 1.0,
                                 rows > 1 ? (double)(rows - 1) : 1.0);
        ptx_scrollbar_allocate(app->vscrollbar,
                               (float)(w - SCROLLBAR_W), 0.0f,
                               (float)SCROLLBAR_W, (float)h);
    }

    /* Geometry changed: stored selection coordinates no longer make sense. */
    app->has_selection = false;
    app->selecting = false;
    app->menu_visible = false;
    app->menu_hover = -1;
    app_mark_dirty(app);
}
