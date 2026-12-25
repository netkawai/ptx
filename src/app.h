#ifndef PTX_APP_H
#define PTX_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ptx.h"
#include "ptx_pty.h"

#include <vterm.h>

/*
 * The terminal application's own state.
 *
 * Every UI type here is a ptx_* type from the toolkit layer (ptx.h); the
 * terminal code never names the window-system backend, so the toolkit can be
 * swapped for GTK4/libadwaita without touching this file.
 */

typedef struct PtxAdjustment PtxAdjustment;
typedef struct PtxScrollbar  PtxScrollbar;

/* ---- Tunables ---------------------------------------------------- */
#define FONT_SIZE      16.0f
#define SCROLLBAR_W    12        /* reserved gutter on the right edge */
#define MAX_SCROLLBACK 5000      /* default history depth ([ptx] scrollback) */

/* Synchronized output (?2026): if a program sets it and never clears it, the
 * display would freeze. Present anyway after this long, as other terminals do
 * (Contour/foot/WezTerm use about 1 s). */
#define SYNC_TIMEOUT_US 1000000

/* How pasted text is normalised before it reaches the terminal. Mirrors
 * PtxPasteNewline in config.h (kept here so app.h needs no config include). */
typedef enum {
    PTX_PASTE_CR = 0,       /* '\n' -> '\r' (Enter) */
    PTX_PASTE_AS_IS,        /* write the clipboard bytes unchanged */
    PTX_PASTE_LF,           /* drop '\r', keep '\n' */
} PtxPasteMode;

#define MENU_PAD        6        /* padding around the context menu items */
#define MENU_ITEM_PADX  12       /* horizontal padding inside a menu item */

/* Flags packed into SbCell.flags */
#define F_FG        0x01
#define F_BG        0x02
#define F_BOLD      0x04
#define F_UNDERLINE 0x08
#define F_REVERSE   0x10

/*
 * A single stored cell. Deliberately compact: a full VTermScreenCell is ~56
 * bytes, which would cost tens of MB at MAX_SCROLLBACK. We only keep what the
 * renderer needs.
 */
typedef struct {
    uint32_t chars[VTERM_MAX_CHARS_PER_CELL];
    uint8_t  width;
    uint8_t  flags;
    uint8_t  fg_r, fg_g, fg_b;
    uint8_t  bg_r, bg_g, bg_b;
} SbCell;

typedef struct {
    SbCell *cells;
    int     cols;
} SbLine;

typedef struct {
    SbLine *lines;
    int     len;
    int     cap;
} Scrollback;

typedef struct {
    /* Application and its window (GtkApplicationWindow). */
    PtxApplication  *application;
    PtxMainContext  *main_context;
    PtxFont         *font;         /* opaque handle from ptx_font_new() */
    PtxEventHandler  event_handler;

    VTerm           *vterm;
    VTermScreen     *vts;

    PtxPty          *pty;
    PtxThread       *read_thread;
    volatile bool    running;

    /* Diagnostics: set by serial_attach(), used to tag debug traces and to
     * poll traffic without parsing logs. */
    bool             serial_mode;
    int              tx_bytes;     /* bytes handed to the device (atomic) */
    int              rx_bytes;     /* bytes received from the device */

    /* libvterm is not thread-safe: the PTY reader thread and the main/render
     * thread both touch it, so every access is serialised on this lock. */
    PtxMutex        *vterm_lock;
    /* Set by the PTY reader, consumed by the main loop (g_atomic_int_*). */
    int              dirty;

    Scrollback       sb;
    int              scrollback_limit;   /* [ptx] scrollback, MAX_SCROLLBACK */
    PtxPasteMode     paste_newline;      /* [ptx] paste-newline */
    /* Model for the viewport. `value` is the number of lines scrolled up
     * from the live screen: 0 = bottom (live), upper - page_size = oldest.
     * upper = scrollback lines + screen rows, page_size = screen rows. */
    PtxAdjustment   *vadjustment;
    PtxScrollbar    *vscrollbar;

    /* Selection is stored in absolute "combined buffer" coordinates
     * (scrollback lines first, then the live screen rows) so it stays put
     * while the view scrolls. */
    bool             has_selection;
    bool             selecting;
    int              sel_start_row, sel_start_col;
    int              sel_end_row,   sel_end_col;

    bool             alt_held;

    /* Cursor visibility (DECTCEM, ESC[?25h / ESC[?25l). The PTY reader's
     * libvterm callbacks (settermprop, movecursor) mirror it here; the renderer
     * reads it to decide whether to draw a cursor at all. Atomically accessed
     * because it crosses the reader/render threads. */
    int              cursor_visible;

    /* Synchronized output (?2026). "sync_active" is set while the program is
     * batching a frame; the main loop defers presenting until it clears (or
     * "sync_deadline_us" passes). Written by the reader, read by the main
     * loop, so these are atomic. See docs/escape-sequences.md §4. */
    int              sync_active;
    int64_t          sync_deadline_us;

    /* Context menu. The toolkit has no menu widget, so this is a small
     * overlay we draw and hit-test ourselves. */
    bool             menu_visible;
    bool             menu_ignore_up;   /* swallow release of the opening click */
    float            menu_x, menu_y;   /* top-left, window coordinates */
    int              menu_w, menu_h;
    int              menu_hover;       /* hovered item index, or -1 */

    /* Cached metrics */
    int              glyph_w, glyph_h;
    int              cols, rows;
    int              win_w, win_h;

    /* Window title parts and last applied title. */
    char             folder_name[256];
    char             shell_name[128];
    char             title[512];
} TerminalApp;

/* Mark the app dirty so the main loop redraws. Safe to call from any thread. */
static inline void app_mark_dirty(TerminalApp *app) {
    ptx_atomic_int_set(&app->dirty, 1);
}

/* Takes the dirty flag, returning whether a redraw is needed. Main thread. */
static inline bool app_take_dirty(TerminalApp *app) {
    return ptx_atomic_int_exchange(&app->dirty, 0) != 0;
}

#endif /* PTX_APP_H */
