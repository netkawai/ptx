#ifndef PTX_PTY_H
#define PTX_PTY_H

/*
 * Platform-neutral shell session (the terminal's PTY).
 *
 * POSIX implements this with forkpty() in src/pty_posix.c; Windows implements
 * it with ConPTY + Windows PowerShell in ms-windows/src/pty_conpty.c.
 */

#include <stdbool.h>
#include <stddef.h>

#include "ptx_error.h"

typedef struct PtxPty PtxPty;

typedef enum {
    PTX_PTY_READ_DATA,
    PTX_PTY_READ_AGAIN,
    PTX_PTY_READ_EOF,
    PTX_PTY_READ_ERROR
} PtxPtyReadResult;

/* Spawn the platform shell at the given initial character grid size. */
PtxPty *ptx_pty_spawn(int rows, int cols, PtxError **error);

/* Wrap an existing POSIX descriptor (serial backend and PTY tests). */
PtxPty *ptx_pty_from_fd(int fd);

/* Read one chunk. On DATA, *bytes is a PtxBytes to release with
 * ptx_bytes_unref(). AGAIN means no data was available right now. */
PtxPtyReadResult ptx_pty_read(PtxPty *pty, size_t max,
                              void **bytes, PtxError **error);

/* Write all bytes (or enqueue them on Windows); returns bytes accepted. */
size_t ptx_pty_write(PtxPty *pty, const void *data, size_t len);

/* Tell the child about a new grid size. */
bool ptx_pty_resize(PtxPty *pty, int rows, int cols,
                    int width_px, int height_px);

/* Unblock I/O and stop the child; safe to call more than once. */
void ptx_pty_shutdown(PtxPty *pty);

/* Release all resources. Calls ptx_pty_shutdown() if needed. */
void ptx_pty_free(PtxPty *pty);

#endif /* PTX_PTY_H */
