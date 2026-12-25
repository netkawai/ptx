/*
 * Regression tests for two full-screen-TUI bugs. Both run through the real PTY
 * reader (terminal.c's reader thread), so the stream normaliser (src/scp.c)
 * and the libvterm callbacks are exercised exactly as ptx runs them:
 *
 *   1. Cursor visibility (DECTCEM, ESC[?25h / ESC[?25l). The reader mirrors the
 *      flag into app->cursor_visible, so draw_cursor() stops painting a cursor
 *      the application has hidden. opencode hides the cursor for every frame.
 *
 *   2. Bare CSI s / CSI u (SCP / RCP). The vendored libvterm parses "ESC[s" as
 *      DECSLRM, which homes the cursor to (0,0). The normaliser turns it into
 *      DECSC ("ESC 7"), so a TUI that saves the cursor before ESC[?1049h
 *      restores the shell prompt position on quit. Without it the next prompt
 *      is written over the top of the scrollback.
 *
 * No window, no GPU: a real PTY pair feeds the terminal engine.
 */
#undef NDEBUG
#define _GNU_SOURCE               /* posix_openpt / grantpt / unlockpt / ptsname */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__linux__)
#include <pty.h>
#else
#include <util.h>
#endif

#include <vterm.h>

#include "app.h"
#include "ptx.h"
#include "serial.h"
#include "terminal.h"

static int open_pty_pair(int *master, char *slave_name, size_t name_len) {
    int m = posix_openpt(O_RDWR | O_NOCTTY);
    assert(m >= 0);
    assert(grantpt(m) == 0);
    assert(unlockpt(m) == 0);
    const char *name = ptsname(m);
    assert(name != NULL);
    snprintf(slave_name, name_len, "%s", name);
    *master = m;
    return m;
}

/* Builds the terminal state main.c builds, minus the window: a UTF-8 libvterm
 * with the real screen callbacks and the alternate screen enabled. */
static void app_init(TerminalApp *app) {
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->cursor_visible = 1;
    app->rows = 6;
    app->cols = 40;
    app->vterm_lock = ptx_mutex_new();
    app->vterm = vterm_new(app->rows, app->cols);
    vterm_set_utf8(app->vterm, 1);
    app->vts = vterm_obtain_screen(app->vterm);
    vterm_screen_set_callbacks(app->vts, &ptx_screen_callbacks, app);
    vterm_screen_enable_altscreen(app->vts, 1);
    vterm_screen_reset(app->vts, 1);
}

static void app_free(TerminalApp *app) {
    terminal_free(app);
    vterm_free(app->vterm);
    ptx_mutex_free(app->vterm_lock);
}

/* Starts the real reader thread on a PTY slave, the way serial_attach() does:
 * raw termios (without it the slave line-buffers the escape bytes) and a
 * non-blocking fd. */
static bool attach(TerminalApp *app, const char *slave) {
    int fd = ptx_io_open(slave, NULL);
    if (fd < 0) return false;
    PtxSerialConfig raw = { PTX_SERIAL_BAUD_115200, 0, 1, 8, false };
    if (!ptx_serial_configure(fd, &raw, NULL)) {
        ptx_io_close(fd);
        return false;
    }
    ptx_io_set_nonblocking(fd);
    app->pty = ptx_pty_from_fd(fd);
    if (!app->pty) {
        ptx_io_close(fd);
        return false;
    }
    app->read_thread = terminal_start_reader(app);
    return app->read_thread != NULL;
}

/* Reads a screen cell's first codepoint under the engine lock. */
static uint32_t cell_at(TerminalApp *app, int row, int col) {
    VTermScreenCell cell;
    memset(&cell, 0, sizeof(cell));
    ptx_mutex_lock(app->vterm_lock);
    vterm_screen_get_cell(app->vts, (VTermPos){ row, col }, &cell);
    ptx_mutex_unlock(app->vterm_lock);
    return cell.chars[0];
}

/* Reads the cursor position under the engine lock. */
static VTermPos cursor(TerminalApp *app) {
    VTermPos p;
    ptx_mutex_lock(app->vterm_lock);
    vterm_state_get_cursorpos(vterm_obtain_state(app->vterm), &p);
    ptx_mutex_unlock(app->vterm_lock);
    return p;
}

/* Waits for the reader thread to move the cursor to (@row, @col), polling the
 * same way the main loop would; returns false after ~2 s. */
static bool wait_cursor(TerminalApp *app, int row, int col) {
    for (int i = 0; i < 400; i++) {
        VTermPos p = cursor(app);
        if (p.row == row && p.col == col) return true;
        ptx_usleep(5000);
    }
    return false;
}

/* Waits for the reader thread to publish the wanted cursor visibility. */
static bool wait_visible(TerminalApp *app, int want) {
    for (int i = 0; i < 400; i++) {
        if (ptx_atomic_int_get(&app->cursor_visible) == want) return true;
        ptx_usleep(5000);
    }
    return false;
}

/* Writes raw bytes to the PTY master, i.e. what the program on the pty emits. */
static void feed(int master, const char *bytes) {
    size_t len = strlen(bytes);
    assert(write(master, bytes, len) == (ssize_t)len);
}

/* ---- tests -------------------------------------------------------- */

/* Bug 1: DECTCEM must be tracked from the movecursor callback. */
static void test_dectcem_tracked(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);
    assert(attach(&app, slave));               /* starts the reader thread */
    assert(app.read_thread != NULL);

    assert(wait_visible(&app, 1));             /* visible by default */

    feed(master, "\x1b[?25l");                 /* TUI hides the cursor */
    assert(wait_visible(&app, 0));

    feed(master, "\x1b[?25h");                 /* TUI shows it again */
    assert(wait_visible(&app, 1));

    app_free(&app);
    close(master);
    printf("  DECTCEM tracked from movecursor: ok\n");
}

/* Bug 2: a bare ESC[s must save the cursor, not home it. */
static void test_bare_csi_s_does_not_home(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);
    assert(attach(&app, slave));

    /* Fill the screen, leave the cursor at row 2 col 4 (ESC[3;5H is 1-based). */
    feed(master, "$ prompt");
    assert(wait_cursor(&app, 0, 8));
    feed(master, "\r\n\x1b[3;5H");
    assert(wait_cursor(&app, 2, 4));

    /* A TUI saves the cursor with a bare ESC[s, enters the alternate screen,
     * paints, and leaves. libvterm alone homes the cursor to (0,0) here. */
    feed(master, "\x1b[s\x1b[?1049h\x1b[2J\x1b[1;1HTUI");
    assert(wait_cursor(&app, 0, 3));
    assert(cell_at(&app, 0, 0) == 'T');

    feed(master, "\x1b[?1049l");
    assert(wait_cursor(&app, 2, 4));           /* restored, not homed */

    /* The shell's next prompt continues at the saved position. */
    feed(master, "$ ");
    assert(wait_cursor(&app, 2, 6));
    assert(cell_at(&app, 2, 4) == '$');

    app_free(&app);
    close(master);
    printf("  bare ESC[s saves the cursor (no homing): ok\n");
}

/* The normaliser must only touch a *bare* CSI s/u. A parameterised CSI
 * ("ESC[5s", DECSLRM) must pass through untouched, not be turned into a cursor
 * save, and only the bare form should then drive the save/restore. */
static void test_rewrite_is_narrow(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);
    assert(attach(&app, slave));

    /* Move to (1,2), then a parameterised CSI (DECSLRM) must not save it as a
     * cursor save. Then a bare ESC[s saves (0,2); ESC[?1049h ... 1049l must
     * restore that saved position, proving only the bare form was rewritten. */
    feed(master, "\x1b[2;3HX");
    assert(wait_cursor(&app, 1, 3));           /* X written, cursor after it */
    feed(master, "\x1b[5s");                    /* DECSLRM, not SCP */
    feed(master, "\x1b[1;3H");
    assert(wait_cursor(&app, 0, 2));
    feed(master, "\x1b[s\x1b[?1049hTUI\x1b[?1049l");
    assert(wait_cursor(&app, 0, 2));           /* saved by the bare ESC[s */

    app_free(&app);
    close(master);
    printf("  rewrite leaves parameterised CSI alone: ok\n");
}

/* Synchronized output (?2026): the reader must report the toggles so the main
 * loop can defer presentation, while the terminal state keeps advancing. */
static void test_sync_output_reported(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);
    assert(attach(&app, slave));

    /* A frame: begin sync, paint, end sync. The text must land on screen
     * regardless of the mode (state always advances), and sync_active must
     * follow the toggles. */
    feed(master, "\x1b[?2026h" "SYNCED");
    for (int i = 0; i < 400 && cell_at(&app, 0, 5) != 'D'; i++)
        ptx_usleep(5000);
    assert(cell_at(&app, 0, 0) == 'S');
    assert(cell_at(&app, 0, 5) == 'D');
    assert(ptx_atomic_int_get(&app.sync_active) == 1);

    feed(master, "\x1b[?2026l");
    for (int i = 0; i < 400 && ptx_atomic_int_get(&app.sync_active) != 0; i++)
        ptx_usleep(5000);
    assert(ptx_atomic_int_get(&app.sync_active) == 0);

    app_free(&app);
    close(master);
    printf("  synchronized output (?2026) reported: ok\n");
}

int main(void) {
    test_dectcem_tracked();
    test_bare_csi_s_does_not_home();
    test_rewrite_is_narrow();
    test_sync_output_reported();
    printf("test_cursor: all ok\n");
    return 0;
}
