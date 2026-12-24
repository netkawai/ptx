#define _POSIX_C_SOURCE 200809L

#include "ptx.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* Pipes and descriptors (GIOStream)                                   */
/* ------------------------------------------------------------------ */

bool ptx_io_open_pipe(int *read_fd, int *write_fd) {
    int fds[2];
    if (pipe(fds) != 0) return false;
    for (int i = 0; i < 2; i++) {
        fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL, 0) | O_NONBLOCK);
        fcntl(fds[i], F_SETFD, FD_CLOEXEC);
    }
    if (read_fd) *read_fd = fds[0];
    if (write_fd) *write_fd = fds[1];
    return true;
}

int ptx_io_open(const char *host, PtxError **error) {
    int fd = open(host, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd < 0 && error && !*error)
        *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, strerror(errno));
    return fd;
}

void ptx_io_close(int fd) {
    if (fd >= 0) close(fd);
}

void ptx_io_set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags != -1) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

bool ptx_io_set_winsize(int fd, int rows, int cols, int width_px,
                        int height_px) {
    struct winsize ws = {
        .ws_row = (unsigned short)rows,
        .ws_col = (unsigned short)cols,
        .ws_xpixel = (unsigned short)width_px,
        .ws_ypixel = (unsigned short)height_px,
    };
    return ioctl(fd, TIOCSWINSZ, &ws) == 0;
}

void *ptx_io_read(int fd, size_t max) {
    unsigned char *buf = malloc(max + 1);
    if (!buf) return NULL;

    ssize_t n;
    do {
        n = read(fd, buf, max);
    } while (n < 0 && errno == EINTR);

    if (n <= 0) { free(buf); return NULL; }
    void *bytes = ptx_bytes_new(buf, (size_t)n);
    free(buf);
    return bytes;
}

size_t ptx_io_write_all(int fd, const void *data, size_t size) {
    const char *p = data;
    size_t written = 0;
    int eagain = 0;
    while (written < size) {
        ssize_t n = write(fd, p + written, size - written);
        if (n > 0) { written += (size_t)n; eagain = 0; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            /* A serial peer or child may be slow, but if it never drains
             * (gone, or the feed is not running) give up instead of
             * spinning forever. ~5 s with 1 ms backoff. */
            if (++eagain > 5000) break;
            ptx_usleep(1000);
            continue;
        }
        break;
    }
    return written;
}
