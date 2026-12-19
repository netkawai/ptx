#define _POSIX_C_SOURCE 200809L   /* setenv, forkpty, ioctl */

#include "terminal.h"
#include "buffer.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * forkpty() lives in <util.h> on macOS/BSD, but glibc (Linux) exposes it in
 * <pty.h> instead. POSIX does not standardise a pty header, so pick the right
 * one per platform.
 */
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
#include <util.h>
#elif defined(__linux__)
#include <pty.h>
#elif defined(__sun)
#include <fcntl.h>
#include <stdlib.h>
#include <sys/types.h>
#else
#include <pty.h>        /* best-effort fallback for other libc implementations */
#endif

/* ------------------------------------------------------------------ */
/* libvterm screen callbacks                                           */
/* ------------------------------------------------------------------ */

static int cb_damage(VTermRect rect, void *user) {
    (void)rect;
    app_mark_dirty(user);
    return 1;
}
static int cb_moverect(VTermRect dest, VTermRect src, void *user) {
    (void)dest; (void)src;
    app_mark_dirty(user);
    return 1;
}
static int cb_movecursor(VTermPos pos, VTermPos old, int visible, void *user) {
    (void)pos; (void)old; (void)visible;
    app_mark_dirty(user);
    return 1;
}
static int cb_bell(void *user) { (void)user; return 1; }
static int cb_resize(int rows, int cols, void *user) {
    (void)rows; (void)cols;
    app_mark_dirty(user);
    return 1;
}

static int cb_sb_pushline(int cols, const VTermScreenCell *cells, void *user) {
    buffer_push_line(user, cols, cells);
    return 1;
}
static int cb_sb_popline(int cols, VTermScreenCell *cells, void *user) {
    return buffer_pop_line(user, cols, cells) ? 1 : 0;
}
static int cb_sb_clear(void *user) {
    buffer_clear(user);
    return 1;
}

VTermScreenCallbacks ptx_screen_callbacks = {
    .damage      = cb_damage,
    .moverect    = cb_moverect,
    .movecursor  = cb_movecursor,
    .bell        = cb_bell,
    .resize      = cb_resize,
    .sb_pushline = cb_sb_pushline,
    .sb_popline  = cb_sb_popline,
    .sb_clear    = cb_sb_clear,
};

/* ------------------------------------------------------------------ */
/* PTY reader thread                                                   */
/* ------------------------------------------------------------------ */

static int pty_read_worker(void *data) {
    TerminalApp *app = data;

    while (app->running) {
        void *bytes = ptx_io_read(app->pty_master, 4096);
        if (!bytes) {
            /* Nothing available (EAGAIN) or the child is gone. The helper
             * returns NULL for both; a closed pty shows up as EOF below. */
            if (!app->running) break;
            ptx_usleep(4000);
            continue;
        }

        size_t size = 0;
        const char *data_bytes = ptx_bytes_get_data(bytes, &size);

        /* PTX_DEBUG=pty|serial traces exactly what the device delivered,
         * before libvterm decodes it. */
        ptx_debug_bytes(app->serial_mode ? "serial" : "pty", "<-",
                        data_bytes, size);
        ptx_debug_count_rx(app, size);

        ptx_mutex_lock(app->vterm_lock);
        vterm_input_write(app->vterm, data_bytes, size);
        ptx_mutex_unlock(app->vterm_lock);

        ptx_bytes_unref(bytes);
        app_mark_dirty(app);
    }
    return 0;
}

PtxThread *terminal_start_reader(TerminalApp *app) {
    app->read_thread = ptx_thread_new("PTY_Reader", pty_read_worker, app);
    return app->read_thread;
}

/* ------------------------------------------------------------------ */
/* Spawn                                                               */
/* ------------------------------------------------------------------ */

static const char *const fallback_shells[] = {
    "/bin/zsh", "/usr/bin/zsh",
    "/bin/bash", "/usr/bin/bash",
    "/bin/sh", NULL
};

static const char *pick_login_shell(void) {
    const char *env_shell = getenv("SHELL");
    if (env_shell && env_shell[0] == '/' && access(env_shell, X_OK) == 0)
        return env_shell;
    for (size_t i = 0; fallback_shells[i]; i++)
        if (access(fallback_shells[i], X_OK) == 0)
            return fallback_shells[i];
    return NULL;
}

bool terminal_spawn(TerminalApp *app) {
    struct winsize ws = {
        .ws_row = (unsigned short)app->rows,
        .ws_col = (unsigned short)app->cols,
    };

    const char *shell = pick_login_shell();

    app->shell_pid = forkpty(&app->pty_master, NULL, NULL, &ws);
    if (app->shell_pid < 0) return false;

    if (app->shell_pid == 0) {
        setenv("TERM", "xterm-256color", 1);
        if (shell) execl(shell, shell, "-l", (char *)NULL);
        execl("/bin/sh", "sh", (char *)NULL);
        _exit(EXIT_FAILURE);
    }

    ptx_io_set_nonblocking(app->pty_master);

    return terminal_start_reader(app) != NULL;
}

void ptx_debug_count_rx(TerminalApp *app, size_t n) {
    if (app) ptx_atomic_int_add(&app->rx_bytes, (int)n);
}

void ptx_debug_count_tx(TerminalApp *app, size_t n) {
    if (app) ptx_atomic_int_add(&app->tx_bytes, (int)n);
}

int ptx_traffic_rx(TerminalApp *app) {
    return app ? ptx_atomic_int_get(&app->rx_bytes) : 0;
}

int ptx_traffic_tx(TerminalApp *app) {
    return app ? ptx_atomic_int_get(&app->tx_bytes) : 0;
}

void terminal_write(TerminalApp *app, const char *buf, size_t len) {
    ptx_debug_bytes(app->serial_mode ? "serial" : "pty", "->", buf, len);
    ptx_debug_count_tx(app, len);
    ptx_io_write_all(app->pty_master, buf, len);
}

void terminal_free(TerminalApp *app) {
    ptx_io_close(app->pty_master);
    app->pty_master = -1;

    if (app->read_thread) {
        app->running = false;
        ptx_thread_join(app->read_thread);
        app->read_thread = NULL;
    }

    if (app->shell_pid > 0) {
        kill(app->shell_pid, SIGKILL);
        /* Non-blocking reap: a shell stuck in an uninterruptible sleep must
         * not freeze application shutdown. */
        for (int attempt = 0; attempt < 100; attempt++) {
            pid_t reaped = waitpid(app->shell_pid, NULL, WNOHANG);
            if (reaped == app->shell_pid || reaped < 0) break;
            ptx_usleep(10 * 1000);
        }
        app->shell_pid = -1;
    }
}
