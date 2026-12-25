#include "app.h"
#include "buffer.h"
#include "config.h"
#include "input.h"
#include "layout.h"
#include "menu.h"
#include "ptx.h"
#include "ptx_platform.h"
#include "render.h"
#include "scrollbar.h"
#include "selection.h"
#include "serial.h"
#include "terminal.h"
#include "title.h"

#include <stdio.h>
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

/* ------------------------------------------------------------------ */
/* Command line                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    const char     *serial_path;    /* --serial DEV, NULL for the shell */
    const char     *config_path;    /* --config PATH, NULL for discovery */
    const char     *info_path;      /* --serial-info DEV: probe and exit */
    PtxSerialConfig serial;         /* raw 8N1 unless config says otherwise */
} CliOptions;

static void usage(FILE *out) {
    fprintf(out,
        "usage: ptx [--serial DEV] [--config PATH]\n"
        "\n"
        "  --serial DEV      open DEV instead of running $SHELL. DEV is any\n"
        "                    character device: a UART (/dev/ttyS0), a USB\n"
        "                    adapter (/dev/ttyUSB0) or a host PTY such as\n"
        "                    build/vm/com2.pty from the QEMU test VM.\n"
        "                    Port settings come from [serial] in the config.\n"
        "  --config PATH     read PATH instead of $PTX_CONFIG, then\n"
        "                    $XDG_CONFIG_HOME/ptx/config (~/.config/ptx/config),\n"
        "                    then /etc/ptx/config. The file uses git-config\n"
        "                    syntax; see docs/config.md.\n"
        "  --serial-info DEV open DEV, apply the [serial] settings, print what\n"
        "                    the driver actually honoured, and exit. Use it to\n"
        "                    verify a real UART (baud/parity/flow control).\n"
        "  -h, --help        show this help\n");
}

#ifndef _WIN32
/* --serial-info: report what the device really applied, so a real UART can
 * be checked from the shell (the unit tests use the same read-back API). */
static int probe_serial(const char *path, const PtxSerialConfig *cfg) {
    PtxError *error = NULL;
    int fd = ptx_io_open(path, &error);
    if (fd < 0) {
        fprintf(stderr, "ptx: %s: %s\n", path,
                error ? ptx_error_get_message(error) : "cannot open");
        ptx_error_free(error);
        return 1;
    }
    bool ok = ptx_serial_configure(fd, cfg, &error);
    if (!ok) {
        fprintf(stderr, "ptx: %s: %s\n", path,
                error ? ptx_error_get_message(error) : "cannot configure");
        ptx_error_free(error);
        ptx_io_close(fd);
        return 1;
    }
    PtxSerialConfig got;
    if (ptx_serial_read_config(fd, &got)) {
        printf("%s\n", path);
        printf("  baud       : %d\n", got.baud);
        printf("  data bits  : %d\n", got.data_bits);
        printf("  parity     : %s\n",
               got.parity ? (got.parity == 'e' ? "even" : "odd") : "none");
        printf("  stop bits  : %d\n", got.stop_bits);
        printf("  flow       : %s\n", got.hardware_flow ? "RTS/CTS" : "none");
        if (got.data_bits != (cfg->data_bits ? cfg->data_bits : 8) ||
            got.parity != cfg->parity)
            printf("  note       : driver normalised the request (PTY?)\n");
    } else {
        printf("%s: no termios (not a character device)\n", path);
    }
    ptx_io_close(fd);
    return 0;
}
#endif /* !_WIN32 */

/* Whether @arg is exactly @name or starts with "@name=". */
static bool is_option(const char *arg, const char *name) {
    size_t len = strlen(name);
    return strncmp(arg, name, len) == 0 && (arg[len] == '\0' || arg[len] == '=');
}

/* Yields the value of an option already matched with is_option(). A bare
 * "--name" takes the next argv entry; a missing one yields "". */
static const char *option_value(const char *arg, const char *name, int argc,
                                char *argv[], int *index) {
    size_t len = strlen(name);
    if (arg[len] == '=') return arg + len + 1;
    return (*index + 1 < argc) ? argv[++*index] : "";
}

/* Returns 0 to continue, 1 to exit successfully, -1 on a usage error. */
static int parse_args(int argc, char *argv[], CliOptions *opts) {
    memset(opts, 0, sizeof(*opts));

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            usage(stdout);
            return 1;
        }
        if (is_option(arg, "--serial-info")) {
            const char *value = option_value(arg, "--serial-info", argc, argv, &i);
            if (value[0] == '\0') {
                fprintf(stderr, "ptx: --serial-info needs a device path\n");
                return -1;
            }
            opts->info_path = value;
            continue;
        }
        if (is_option(arg, "--serial")) {
            const char *value = option_value(arg, "--serial", argc, argv, &i);
            if (value[0] == '\0') {
                fprintf(stderr, "ptx: --serial needs a device path\n");
                return -1;
            }
            opts->serial_path = value;
            continue;
        }
        if (is_option(arg, "--config")) {
            const char *value = option_value(arg, "--config", argc, argv, &i);
            if (value[0] == '\0') {
                fprintf(stderr, "ptx: --config needs a path\n");
                return -1;
            }
            opts->config_path = value;
            continue;
        }
        fprintf(stderr, "ptx: unknown argument: %s\n", arg);
        usage(stderr);
        return -1;
    }
    return 0;
}

static bool load_font(TerminalApp *app) {
    char candidate[4096];
    for (int i = 0; ptx_platform_font_candidate(i, candidate,
                                                sizeof(candidate)); i++) {
        PtxError *error = NULL;
        app->font = ptx_font_new(candidate, FONT_SIZE, &error);
        if (app->font) {
            ptx_message("Using font: %s", candidate);
            return true;
        }
        ptx_warning("Cannot load %s: %s", candidate,
                    ptx_error_get_message(error));
        ptx_error_free(error);
    }
    ptx_warning("Failed to load a monospace font");
    return false;
}

/* Serial path string owned by the resolved config, freed with it. The config
 * outlives every local in main(), so this is the only bookkeeping needed. */
static const char *g_config_serial_path;

static void shutdown_app(TerminalApp *app) {
    terminal_free(app);
    serial_cleanup();
    ptx_config_finish();
    layout_free(app);
    buffer_free(app);

    ptx_font_free(app->font);
    app->font = NULL;

    ptx_main_context_free(app->main_context);
    ptx_mutex_free(app->vterm_lock);

    vterm_free(app->vterm);
    ptx_application_unref(app->application);

    if (g_config_serial_path) {
        free((void *)g_config_serial_path);
        g_config_serial_path = NULL;
    }
}

/* 500 ms source: request a redraw so the cursor keeps blinking even when the
 * program is idle. Without this, the blink only advanced when some other event
 * (output, input) happened to redraw, so an idle cursor froze (and, if it
 * froze in the "off" phase, looked permanently missing). */
static bool blink_tick(void *user_data) {
    TerminalApp *app = user_data;
    /* Nothing to blink while scrolled into history, or while the program has
     * hidden the cursor (full-screen TUIs). */
    if (ptx_atomic_int_get(&app->cursor_visible) && viewport_offset(app) == 0)
        app_mark_dirty(app);
    return true;   /* keep ticking */
}

int ptx_main(int argc, char *argv[]) {
    CliOptions opts;
    int parsed = parse_args(argc, argv, &opts);
    if (parsed > 0) return 0;
    if (parsed < 0) return 2;

    /* Layer the config under the CLI: --serial overrides serial.path, and
     * --config replaces file discovery. */
    PtxConfig config = { 0 };
    PtxError *error = NULL;
    ptx_config_load(&config, opts.config_path, &error);
    if (error) {
        ptx_warning("Config: %s", ptx_error_get_message(error));
        ptx_error_free(error);
        error = NULL;
    }
    if (ptx_config_path())
        ptx_message("Using config: %s", ptx_config_path());

    if (!opts.serial_path) {
        opts.serial_path = config.serial_path;
        g_config_serial_path = config.serial_path;   /* owned by config */
    }
    opts.serial.baud          = (PtxSerialBaud)config.baud;
    opts.serial.data_bits     = config.data_bits;
    opts.serial.stop_bits     = config.stop_bits;
    opts.serial.parity        = config.parity;
    opts.serial.hardware_flow = config.hardware_flow;

#ifdef _WIN32
    if (opts.serial_path || opts.info_path) {
        fprintf(stderr, "ptx: serial ports are not supported on Windows yet\n");
        g_config_serial_path = NULL;
        ptx_config_free_values(&config);
        ptx_config_finish();
        return 2;
    }
#else
    if (opts.info_path) {
        int rc = probe_serial(opts.info_path, &opts.serial);
        g_config_serial_path = NULL;     /* owned by config, freed below */
        ptx_config_free_values(&config);
        ptx_config_finish();
        return rc;
    }
#endif

    TerminalApp app = { .running = true };
    /* DECTCEM starts visible; the reader's callbacks update it from the
     * application's ESC[?25h / ESC[?25l. */
    app.cursor_visible = 1;
    app.rows = config.rows > 0 ? config.rows : 24;
    app.cols = config.cols > 0 ? config.cols : 80;
    app.scrollback_limit = config.scrollback;
    app.paste_newline = config.paste_newline;
    app_mark_dirty(&app);
    app.vterm_lock = ptx_mutex_new();
    app.application = ptx_application_new("com.netkawai.ptx",
                                          PTX_APPLICATION_FLAGS_NONE, &error);
    if (!app.application) {
        ptx_warning("Cannot create the application: %s",
                    ptx_error_get_message(error));
        ptx_error_free(error);
        ptx_mutex_free(app.vterm_lock);
        return 1;
    }

    if (!opts.serial_path)
        ptx_title_normalize_cwd();
    terminal_title_init(&app, opts.serial_path);
    char title[sizeof(app.title)];
    ptx_title_format(app.folder_name, app.shell_name, app.cols, app.rows,
                     title, sizeof(title));

    PtxWindow window = { title, 720, 400 };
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

    /* Default to 80x24 (or [ptx] cols/rows), unless that window would not
     * fit on the current display; the layout pass below derives the final
     * grid from the clamped client size. */
    layout_apply_initial_size(&app, app.cols, app.rows);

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

    /* --serial replaces the shell: the session reads from a UART/PTY instead
     * of a forked login shell, but shares the reader thread and screen. */
    bool attached = opts.serial_path
                        ? serial_attach(&app, opts.serial_path, &opts.serial,
                                        &error)
                        : terminal_spawn(&app, &error);
    if (!attached) {
        if (opts.serial_path)
            ptx_warning("Cannot open serial port %s: %s", opts.serial_path,
                        error ? ptx_error_get_message(error) : "unknown error");
        else
            ptx_warning("Cannot start shell: %s",
                        error ? ptx_error_get_message(error) : "unknown error");
        ptx_error_free(error);
        shutdown_app(&app);
        return 1;
    }
    if (opts.serial_path)
        ptx_message("Serial port: %s (%d baud, %d%c%d, %s flow)",
                    opts.serial_path, config.baud, config.data_bits,
                    config.parity ? config.parity : 'N', config.stop_bits,
                    config.hardware_flow ? "RTS/CTS" : "none");

    recompute_layout(&app, ptx_application_get_width(app.application),
                     ptx_application_get_height(app.application));

    app.main_context = ptx_main_context_new(app.application);
    ptx_application_set_event_handler(app.application, handle_event, &app);

    /* Drive the cursor blink from a timer, not from within a render. */
    ptx_main_context_timeout_add(app.main_context, 500, blink_tick, &app);

    while (app.running) {
        ptx_main_context_iteration(app.main_context, true, 4);

        /* Synchronized output (?2026): the reader sets sync_active while a
         * program batches a frame. Hold presentation until it clears or the
         * safety timeout passes, so the screen updates in one piece. The
         * terminal state is still parsed and rendered meanwhile; only the
         * present is deferred (see ptx_application_set_presentation_paused). */
        bool pause = ptx_atomic_int_get(&app.sync_active) != 0;
        if (pause && ptx_get_monotonic_time() > app.sync_deadline_us) {
            ptx_atomic_int_set(&app.sync_active, 0);   /* timeout: show anyway */
            pause = false;
        }
        ptx_application_set_presentation_paused(app.application, pause);

        if (app_take_dirty(&app))
            render_terminal_cells(&app);
    }

    shutdown_app(&app);
    return 0;
}

#ifndef _WIN32
int main(int argc, char *argv[]) {
    return ptx_main(argc, argv);
}
#endif
