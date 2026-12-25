#define _POSIX_C_SOURCE 200809L   /* forkpty, setenv */

#include "ptx_pty.h"
#include "ptx.h"
#include "ptx_platform.h"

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

struct PtxPty {
    int   fd;
    pid_t pid;          /* > 0 when this session owns a forked shell */
};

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

PtxPty *ptx_pty_spawn(int rows, int cols, PtxError **error) {
    struct winsize ws = {
        .ws_row = (unsigned short)rows,
        .ws_col = (unsigned short)cols,
    };

    int master = -1;
    pid_t pid = forkpty(&master, NULL, NULL, &ws);
    if (pid < 0) {
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, strerror(errno));
        return NULL;
    }

    if (pid == 0) {
        const char *shell = pick_login_shell();
        setenv("TERM", "xterm-256color", 1);
        if (shell) execl(shell, shell, "-l", (char *)NULL);
        execl("/bin/sh", "sh", (char *)NULL);
        _exit(EXIT_FAILURE);
    }

    PtxPty *pty = calloc(1, sizeof(*pty));
    if (!pty) {
        kill(pid, SIGKILL);
        close(master);
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, "Out of memory");
        return NULL;
    }
    pty->fd = master;
    pty->pid = pid;
    ptx_io_set_nonblocking(master);
    return pty;
}

PtxPty *ptx_pty_from_fd(int fd) {
    if (fd < 0) return NULL;
    PtxPty *pty = calloc(1, sizeof(*pty));
    if (!pty) return NULL;
    pty->fd = fd;
    pty->pid = -1;
    return pty;
}

PtxPtyReadResult ptx_pty_read(PtxPty *pty, size_t max,
                              void **bytes, PtxError **error) {
    if (bytes) *bytes = NULL;
    if (!pty || pty->fd < 0) return PTX_PTY_READ_EOF;
    if (max == 0) max = 1;

    unsigned char *buf = malloc(max);
    if (!buf) {
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, "Out of memory");
        return PTX_PTY_READ_ERROR;
    }

    ssize_t n;
    do {
        n = read(pty->fd, buf, max);
    } while (n < 0 && errno == EINTR);

    if (n > 0) {
        void *chunk = ptx_bytes_new(buf, (size_t)n);
        free(buf);
        if (!chunk) {
            if (error && !*error)
                *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, "Out of memory");
            return PTX_PTY_READ_ERROR;
        }
        if (bytes) *bytes = chunk;
        return PTX_PTY_READ_DATA;
    }

    free(buf);
    /* A non-blocking tty read can return 0 when no data is available (notably
     * on macOS with VMIN=0/VTIME=0, which the serial backend sets). Treat it
     * like EAGAIN so an idle session does not make the reader thread exit;
     * teardown stops the loop through app->running. */
    if (n == 0) return PTX_PTY_READ_AGAIN;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return PTX_PTY_READ_AGAIN;
    if (error && !*error)
        *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, strerror(errno));
    return PTX_PTY_READ_ERROR;
}

size_t ptx_pty_write(PtxPty *pty, const void *data, size_t len) {
    if (!pty || pty->fd < 0 || !data) return 0;
    return ptx_io_write_all(pty->fd, data, len);
}

bool ptx_pty_resize(PtxPty *pty, int rows, int cols,
                    int width_px, int height_px) {
    if (!pty || pty->fd < 0) return false;
    return ptx_io_set_winsize(pty->fd, rows, cols, width_px, height_px);
}

void ptx_pty_shutdown(PtxPty *pty) {
    if (!pty) return;

    if (pty->fd >= 0) {
        ptx_io_close(pty->fd);
        pty->fd = -1;
    }

    if (pty->pid > 0) {
        kill(pty->pid, SIGKILL);
        /* Non-blocking reap: a shell stuck in an uninterruptible sleep must
         * not freeze application shutdown. */
        for (int attempt = 0; attempt < 100; attempt++) {
            pid_t reaped = waitpid(pty->pid, NULL, WNOHANG);
            if (reaped == pty->pid || reaped < 0) break;
            ptx_usleep(10 * 1000);
        }
        pty->pid = -1;
    }
}

void ptx_pty_free(PtxPty *pty) {
    if (!pty) return;
    ptx_pty_shutdown(pty);
    free(pty);
}
