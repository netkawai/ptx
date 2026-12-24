#include "menu.h"
#include "ptx.h"
#include "selection.h"

#include <string.h>

/* The toolkit has no menu widget, so the menu is an overlay drawn into the
 * frame's scene, and menu_item_rect() is the single source of both the drawn
 * items and their hit-test. */

enum { MENU_COPY, MENU_PASTE, MENU_ITEM_COUNT };

static const char *const menu_labels[MENU_ITEM_COUNT] = { "Copy", "Paste" };

static bool menu_item_enabled(TerminalApp *app, int item) {
    switch (item) {
        case MENU_COPY:  return app->has_selection;
        case MENU_PASTE: return true;
        default:         return false;
    }
}

static int menu_item_height(TerminalApp *app) {
    return app->glyph_h + 10;
}

static PtxRect menu_item_rect(TerminalApp *app, int item) {
    int item_h = menu_item_height(app);
    return PTX_RECT_INIT(app->menu_x + (float)MENU_PAD,
                         app->menu_y + (float)MENU_PAD +
                             (float)(item * item_h),
                         (float)(app->menu_w - MENU_PAD * 2),
                         (float)item_h);
}

/* The scene built by the last frame's draw_context_menu(). This is a no-op
 * marker: the menu state lives on the app, so nothing per-scene is kept. */

void menu_open(TerminalApp *app, float x, float y) {
    int text_w = 0;
    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        PtxLayout *layout = ptx_text_get_layout(menu_labels[i], -1, app->font);
        int w = 0;
        ptx_layout_get_pixel_size(layout, &w, NULL);
        ptx_layout_free(layout);
        if (w > text_w) text_w = w;
    }

    app->menu_w = text_w + MENU_ITEM_PADX * 2;
    app->menu_h = MENU_PAD * 2 + menu_item_height(app) * MENU_ITEM_COUNT;

    /* Keep the whole menu on screen. */
    if (x + app->menu_w > app->win_w) x = (float)(app->win_w - app->menu_w);
    if (y + app->menu_h > app->win_h) y = (float)(app->win_h - app->menu_h);
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    app->menu_x = x;
    app->menu_y = y;
    app->menu_visible = true;
    app->menu_hover = -1;
    app->menu_ignore_up = true;   /* don't let the opening release select text */
    app_mark_dirty(app);
}

void menu_close(TerminalApp *app) {
    if (!app->menu_visible) return;
    app->menu_visible = false;
    app->menu_hover = -1;
    app_mark_dirty(app);
}

int menu_hit(TerminalApp *app, float mx, float my) {
    if (!app->menu_visible) return -1;
    PtxRect frame = PTX_RECT_INIT(app->menu_x, app->menu_y,
                                  (float)app->menu_w, (float)app->menu_h);
    if (!ptx_rect_contains_point(&frame, mx, my))
        return -1;

    /* The draw code uses menu_item_rect() too, so the hit shape cannot drift
     * from what is on screen. A point in the frame but in no item is padding. */
    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        PtxRect item = menu_item_rect(app, i);
        if (ptx_rect_contains_point(&item, mx, my)) return i;
    }
    return -2;
}

void menu_activate(TerminalApp *app, int item) {
    if (!menu_item_enabled(app, item)) return;
    switch (item) {
        case MENU_COPY:  copy_selection(app);  break;
        case MENU_PASTE: paste_clipboard(app); break;
        default: break;
    }
}

void draw_context_menu(TerminalApp *app, PtxScene *scene) {
    if (!app->menu_visible || !scene) return;

    PtxRect frame = PTX_RECT_INIT(app->menu_x, app->menu_y,
                                  (float)app->menu_w, (float)app->menu_h);

    PtxColor shadow = { 0.0f, 0.0f, 0.0f, 90 / 255.0f };
    PtxRect shadow_rect = PTX_RECT_INIT(app->menu_x + 3.0f,
                                        app->menu_y + 3.0f,
                                        frame.size.width, frame.size.height);
    ptx_snapshot_append_color(scene, &shadow, &shadow_rect);

    PtxColor background = { 46 / 255.0f, 46 / 255.0f, 50 / 255.0f, 1.0f };
    ptx_snapshot_append_color(scene, &background, &frame);

    PtxColor border = { 90 / 255.0f, 90 / 255.0f, 96 / 255.0f, 1.0f };
    ptx_snapshot_append_border(scene, &frame, 1.0f, &border);

    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        PtxRect item = menu_item_rect(app, i);
        bool enabled = menu_item_enabled(app, i);

        if (i == app->menu_hover && enabled) {
            PtxColor hover = { 70 / 255.0f, 110 / 255.0f, 170 / 255.0f, 1.0f };
            ptx_snapshot_append_color(scene, &hover, &item);
        }

        uint8_t c = enabled ? 235 : 120;
        PtxColor text_color;
        ptx_color_from_rgba8(&text_color, c, c, enabled ? 235 : 125, 255);

        PtxLayout *layout = ptx_text_get_layout(menu_labels[i], -1, app->font);
        if (layout) {
            float tx = item.origin.x + MENU_ITEM_PADX;
            float ty = item.origin.y +
                       (item.size.height - app->glyph_h) / 2.0f;
            ptx_snapshot_append_colored_text(scene, layout, &text_color,
                                             tx, ty, NULL, NULL);
            ptx_layout_free(layout);
        }
    }
}
