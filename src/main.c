#include "app.h"
#include "buffer.h"
#include "input.h"
#include "layout.h"
#include "menu.h"
#include "ptx.h"
#include "render.h"
#include "scrollbar.h"
#include "selection.h"
#include "terminal.h"

#include <signal.h>
#include <stdlib.h>
#include <string.h>

/* Scrollbar drag state, kept here so the widget stays application-agnostic. */
static struct {
    bool   active;
    float  start_x, start_y;
    double start_value;
} sb_drag;

static void scrollbar_begin_drag(TerminalApp *app, float mx, float my) {
    if (!app->vscrollbar) return;
    sb_drag.active = true;
    sb_drag.start_x = mx;
    sb_drag.start_y = my;
    sb_drag.start_value = ptx_range_get_value(&app->vscrollbar->range);
    app->vscrollbar->dragging = true;
    app->vscrollbar->fine_tune =
        (ptx_input_get_modifier_state() & PTX_MOD_SHIFT) != 0;
    app_mark_dirty(app);
}

static void scrollbar_end_drag(TerminalApp *app) {
    if (!app->vscrollbar) return;
    sb_drag.active = false;
    app->vscrollbar->dragging = false;
    app->vscrollbar->fine_tune = false;
    app_mark_dirty(app);
}

static void handle_event(PtxApplication *application, const PtxEvent *event,
                         void *user_data) {
    TerminalApp *app = user_data;
    (void)application;
    switch (event->type) {
    case PTX_EVENT_CLOSE_REQUEST:
        app->running = false;
        break;

    case PTX_EVENT_CONFIGURE:
        recompute_layout(app, event->configure.width, event->configure.height);
        break;

    /* The window-system buffer is undefined after an expose, a resize or a
     * restore; always repaint so stale pixels never survive. */
    case PTX_EVENT_EXPOSE:
        app_mark_dirty(app);
        break;

    case PTX_EVENT_TEXT:
        if (app->alt_held) terminal_write(app, "\x1b", 1);
        terminal_write(app, event->text, strlen(event->text));
        scroll_to_end(app);
        break;

    case PTX_EVENT_KEY_PRESS:
        app->alt_held = (event->key.state & PTX_MOD_ALT) != 0;
        if (app->menu_visible) {
            bool was_escape = (event->key.key == PTX_KEY_ESCAPE);
            menu_close(app);
            if (!was_escape)
                handle_key(app, event->key.key, event->key.state);
        } else {
            handle_key(app, event->key.key, event->key.state);
        }
        break;

    case PTX_EVENT_KEY_RELEASE:
        app->alt_held = (event->key.state & PTX_MOD_ALT) != 0;
        break;

    case PTX_EVENT_SCROLL:
        if (app->menu_visible)
            menu_close(app);
        else
            scroll_view_wheel(app, event->scroll.direction,
                              event->scroll.delta_y);
        break;

    case PTX_EVENT_BUTTON_PRESS: {
        float mx = event->button.x, my = event->button.y;
        uint32_t mod = ptx_input_get_modifier_state();

        /* Shift+Right click, or Shift+Ctrl+click on macOS, opens the context
         * menu. The toolkit may report Ctrl+click as a right click, so both
         * spellings are accepted. */
        bool menu_trigger =
            (event->button.button == PTX_BUTTON_SECONDARY && (mod & PTX_MOD_SHIFT)) ||
            (event->button.button == PTX_BUTTON_PRIMARY &&
             (mod & PTX_MOD_SHIFT) && (mod & PTX_MOD_CONTROL));

        if (menu_trigger) {
            menu_open(app, mx, my);
        } else if (app->menu_visible) {
            int hit = menu_hit(app, mx, my);
            if (hit >= 0) {
                menu_activate(app, hit);
                menu_close(app);
            } else if (hit == -1) {
                menu_close(app);   /* click outside dismisses */
            }
            /* hit == -2: on the frame padding, keep it open */
        } else if (event->button.button == PTX_BUTTON_PRIMARY) {
            if (app->vscrollbar && ptx_scrollbar_hit(app->vscrollbar, mx, my)) {
                /* GtkRange: press on the slider starts a drag, press on the
                 * trough pages towards the click. */
                if (ptx_scrollbar_hit_slider(app->vscrollbar, mx, my)) {
                    scrollbar_begin_drag(app, mx, my);
                } else {
                    ptx_scrollbar_click_trough(app->vscrollbar, mx, my);
                    app_mark_dirty(app);
                }
            } else {
                int row, col;
                mouse_to_cell(app, mx, my, &row, &col);
                app->selecting = true;
                app->has_selection = false;
                app->sel_start_row = app->sel_end_row = row;
                app->sel_start_col = app->sel_end_col = col;
                app_mark_dirty(app);
            }
        }
        break;
    }

    case PTX_EVENT_BUTTON_RELEASE:
        if (app->menu_ignore_up) {
            app->menu_ignore_up = false;   /* release of the opening click */
        } else if (event->button.button == PTX_BUTTON_PRIMARY) {
            if (sb_drag.active) {
                scrollbar_end_drag(app);
            } else if (app->selecting) {
                app->selecting = false;
                if (app->has_selection) copy_selection(app);
            }
        }
        break;

    case PTX_EVENT_MOTION_NOTIFY: {
        float mx = event->motion.x, my = event->motion.y;

        /* Adwaita's `.hovering` class: widen the slider under the pointer. */
        if (app->vscrollbar) {
            bool hovering = ptx_scrollbar_hit(app->vscrollbar, mx, my);
            if (hovering != app->vscrollbar->hovering) {
                app->vscrollbar->hovering = hovering;
                app_mark_dirty(app);
            }
        }

        if (app->menu_visible) {
            int hit = menu_hit(app, mx, my);
            int hover = (hit >= 0) ? hit : -1;
            if (hover != app->menu_hover) {
                app->menu_hover = hover;
                app_mark_dirty(app);
            }
        } else if (sb_drag.active) {
            app->vscrollbar->fine_tune =
                (ptx_input_get_modifier_state() & PTX_MOD_SHIFT) != 0;
            ptx_scrollbar_drag(app->vscrollbar, sb_drag.start_x, sb_drag.start_y,
                               mx, my, sb_drag.start_value);
        } else if (app->selecting && event->motion.button) {
            int row, col;
            mouse_to_cell(app, mx, my, &row, &col);
            app->sel_end_row = row;
            app->sel_end_col = col;
            app->has_selection = true;
            app_mark_dirty(app);
        }
        break;
    }

    default:
        break;
    }
}

static bool load_font(TerminalApp *app) {
#if defined(__APPLE__)
    static const char *const candidates[] = {
        "/System/Library/Fonts/Supplemental/Courier New.ttf",
    };
#else
    static const char *const candidates[] = {
        /* Prefer faces with the full box-drawing and block set: TUIs like
         * opencode lean on U+2500..U+259F for their whole layout. */
        "/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
        "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
    };
#endif
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        PtxError *error = NULL;
        app->font = ptx_font_new(candidates[i], FONT_SIZE, &error);
        if (app->font) {
            ptx_message("Using font: %s", candidates[i]);
            return true;
        }
        ptx_warning("Cannot load %s: %s", candidates[i],
                    ptx_error_get_message(error));
        ptx_error_free(error);
    }
    ptx_warning("Failed to load a monospace font");
    return false;
}

static void shutdown_app(TerminalApp *app) {
    terminal_free(app);
    layout_free(app);
    buffer_free(app);

    ptx_font_free(app->font);
    app->font = NULL;

    ptx_main_context_free(app->main_context);
    ptx_mutex_free(app->vterm_lock);

    vterm_free(app->vterm);
    ptx_application_unref(app->application);
}

int main(int argc, char *argv[]) {
    (void)argc; (void)argv;

    TerminalApp app = { .running = true };
    app.rows = 24;
    app.cols = 80;
    app.pty_master = -1;
    app.shell_pid = -1;
    app_mark_dirty(&app);
    app.vterm_lock = ptx_mutex_new();

    PtxError *error = NULL;
    app.application = ptx_application_new("org.ptx.Ptx",
                                          PTX_APPLICATION_FLAGS_NONE, &error);
    if (!app.application) {
        ptx_warning("Cannot create the application: %s",
                    ptx_error_get_message(error));
        ptx_error_free(error);
        ptx_mutex_free(app.vterm_lock);
        return 1;
    }

    PtxWindow window = { "ptx - Resizable Shell Engine", 720, 400 };
    if (!ptx_application_add_window(app.application, &window, &error)) {
        ptx_warning("Cannot create the window: %s",
                    ptx_error_get_message(error));
        ptx_error_free(error);
        shutdown_app(&app);
        return 1;
    }

    if (!load_font(&app)) {
        shutdown_app(&app);
        return 1;
    }

    /* Cell metrics come from the font, as pango_font_get_metrics() supplies
     * them to a GtkDrawingArea. */
    PtxLayout *metrics = ptx_text_get_layout("M", 1, app.font);
    ptx_layout_get_pixel_size(metrics, &app.glyph_w, &app.glyph_h);
    ptx_layout_free(metrics);
    if (app.glyph_w <= 0) app.glyph_w = (int)(FONT_SIZE / 2);
    if (app.glyph_h <= 0) app.glyph_h = (int)FONT_SIZE;

    ptx_application_present(app.application);

    app.vterm = vterm_new(app.rows, app.cols);
    /* TERM is xterm-256color, so the application emits UTF-8. Without this
     * libvterm defaults to non-UTF-8, decodes each byte of a multi-byte
     * glyph through the 94-character GL charset, and the box-drawing
     * glyphs of any ratatui/opencode-style TUI come out as stray 'b's. */
    vterm_set_utf8(app.vterm, 1);
    app.vts = vterm_obtain_screen(app.vterm);
    vterm_screen_set_callbacks(app.vts, &ptx_screen_callbacks, &app);
    /* Allocate the alternate screen up front. Without it, SM/RM 1049 only
     * wipes the primary screen: full-screen TUIs (opencode, vim, less) then
     * leave their content behind when they quit, since the primary screen is
     * never restored on 1049l. Enabling it must happen before the screen is
     * reset/resized, as libvterm sizes the alt buffer from the terminal's
     * construction size. */
    vterm_screen_enable_altscreen(app.vts, 1);
    vterm_screen_reset(app.vts, 1);

    /* The viewport adjustment must exist before the layout pass, which sizes
     * it and allocates the scrollbar that visualises it. */
    buffer_init(&app);
    layout_init(&app);

    if (!terminal_spawn(&app)) {
        shutdown_app(&app);
        return 1;
    }

    recompute_layout(&app, ptx_application_get_width(app.application),
                     ptx_application_get_height(app.application));

    app.main_context = ptx_main_context_new(app.application);
    ptx_application_set_event_handler(app.application, handle_event, &app);

    while (app.running) {
        ptx_main_context_iteration(app.main_context, true, 4);

        if (app_take_dirty(&app))
            render_terminal_cells(&app);
    }

    shutdown_app(&app);
    return 0;
}
