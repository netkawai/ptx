#ifndef PTX_IO_H
#define PTX_IO_H

/*
 * ptx toolkit: threads, locks, file descriptors and the clipboard.
 *
 *   GMutex              -> PtxMutex (ptx_mutex_*)
 *   GThread             -> PtxThread (ptx_thread_new/join)
 *   g_usleep / g_yield  -> ptx_usleep() / ptx_yield()
 *   g_get_monotonic_time-> ptx_get_monotonic_time()
 *   GBytes / GIOStream  -> ptx_bytes_* and ptx_io_* (pipes and device fds)
 *   GdkClipboard        -> PtxClipboard (ptx_clipboard_*)
 *   GdkDevice (modifiers)-> ptx_input_get_modifier_state()
 */

#include "ptx_types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- GMutex ---------------------------------------------------------- */

/**
 * ptx_mutex_new:
 *
 * Creates a recursive lock.
 *
 * Returns: (transfer full) (nullable): the new mutex
 *
 * Equivalent of: g_mutex_init() on an allocated `GMutex`
 */
PtxMutex *ptx_mutex_new(void);

/**
 * ptx_mutex_free:
 * @mutex: (nullable): a `PtxMutex`
 *
 * Releases a mutex. It must not be held.
 *
 * Equivalent of: g_mutex_clear()
 */
void ptx_mutex_free(PtxMutex *mutex);

/**
 * ptx_mutex_lock:
 * @mutex: a `PtxMutex`
 *
 * Blocks until the lock is held by the calling thread.
 *
 * Equivalent of: g_mutex_lock()
 */
void ptx_mutex_lock(PtxMutex *mutex);

/**
 * ptx_mutex_unlock:
 * @mutex: a `PtxMutex`
 *
 * Equivalent of: g_mutex_unlock()
 */
void ptx_mutex_unlock(PtxMutex *mutex);

/* ---- GThread --------------------------------------------------------- */

/**
 * PtxThreadFunc:
 * @user_data: the data passed to the thread
 *
 * A thread entry point.
 *
 * Equivalent of: GThreadFunc
 */
typedef int (*PtxThreadFunc)(void *user_data);

/**
 * ptx_thread_new:
 * @name: a name for the thread (debuggers, logs)
 * @func: the entry point
 * @user_data: data for @func
 *
 * Starts a detached-by-default worker thread.
 *
 * Returns: (transfer full) (nullable): a handle for ptx_thread_join()
 *
 * Equivalent of: g_thread_new()
 */
PtxThread *ptx_thread_new(const char *name, PtxThreadFunc func,
                          void *user_data);

/**
 * ptx_thread_join:
 * @thread: (nullable): a thread returned by ptx_thread_new()
 *
 * Waits for the thread to finish, then releases it.
 *
 * Equivalent of: g_thread_join()
 */
void ptx_thread_join(PtxThread *thread);

/**
 * ptx_thread_is_main_thread:
 *
 * Whether the calling thread is the one that owns the main context (and so
 * the one allowed to touch widgets).
 *
 * Returns: %TRUE on the main thread
 *
 * ptx extension: GTK asserts this; ptx prefers it explicit.
 */
bool ptx_thread_is_main_thread(void);

/* ---- Time / scheduling ---------------------------------------------- */

/**
 * ptx_usleep:
 * @useconds: how long to sleep in microseconds
 *
 * Equivalent of: g_usleep()
 */
void ptx_usleep(uint64_t useconds);

/**
 * ptx_get_monotonic_time:
 *
 * Returns: microseconds since an unspecified start point, monotonic
 *
 * Equivalent of: g_get_monotonic_time()
 */
int64_t ptx_get_monotonic_time(void);

/* ---- GBytes ---------------------------------------------------------- */

/**
 * ptx_bytes_new:
 * @data: the bytes to copy
 * @size: how many
 *
 * Copies @data into a new immutable byte buffer.
 *
 * Returns: (transfer full) (nullable): the buffer
 *
 * Equivalent of: g_bytes_new()
 */
void *ptx_bytes_new(const void *data, size_t size);

/**
 * ptx_bytes_get_data:
 * @bytes: a byte buffer from ptx_bytes_new() or ptx_io_read()
 * @size: (out) (optional): return location for the length
 *
 * Returns: (transfer none) (nullable): the bytes
 *
 * Equivalent of: g_bytes_get_data()
 */
const void *ptx_bytes_get_data(const void *bytes, size_t *size);

/**
 * ptx_bytes_unref:
 * @bytes: (nullable): a byte buffer
 *
 * Equivalent of: g_bytes_unref()
 */
void ptx_bytes_unref(void *bytes);

/* ---- Pipes and file descriptors (GIOStream / GSource) ----------------- */

/**
 * ptx_io_open_pipe:
 * @read_fd: (out) (optional): return location for the read end
 * @write_fd: (out) (optional): return location for the write end
 *
 * Creates a non-blocking, close-on-exec pipe.
 *
 * Returns: %TRUE on success
 *
 * Equivalent of: g_unix_output_stream / `GFileDescriptorBased`
 */
bool ptx_io_open_pipe(int *read_fd, int *write_fd);

/**
 * ptx_io_open:
 * @host: the path to open
 * @error: return location for a `PtxError`, or %NULL
 *
 * Opens a device path (the pty slave) as a termios-capable stream.
 *
 * Returns: a descriptor, or -1 on error
 *
 * Equivalent of: g_open() on a `GFile` in GIO
 */
int ptx_io_open(const char *host, PtxError **error);

/**
 * ptx_io_close:
 * @fd: a descriptor
 *
 * Equivalent of: g_close()
 */
void ptx_io_close(int fd);

/**
 * ptx_io_set_nonblocking:
 * @fd: a descriptor
 *
 * Equivalent of: g_unix_set_fd_nonblocking()
 */
void ptx_io_set_nonblocking(int fd);

/**
 * ptx_io_set_winsize:
 * @fd: a terminal descriptor
 * @rows: rows
 * @cols: columns
 * @width_px: surface width in pixels
 * @height_px: surface height in pixels
 *
 * Tells the terminal on @fd its new size.
 *
 * Returns: %TRUE on success
 *
 * ptx extension: the terminal-specific half of `GSubprocess`' sizing.
 */
bool ptx_io_set_winsize(int fd, int rows, int cols, int width_px,
                        int height_px);

/**
 * ptx_io_read:
 * @fd: a non-blocking descriptor
 * @max: how many bytes to read at most
 *
 * Reads what is available.
 *
 * Returns: (transfer full) (nullable): the bytes, or %NULL when nothing was
 *   available or on error
 *
 * Equivalent of: g_input_stream_read_bytes()
 */
void *ptx_io_read(int fd, size_t max);

/**
 * ptx_io_write_all:
 * @fd: a non-blocking descriptor
 * @data: the bytes
 * @size: how many
 *
 * Writes all of @data, tolerating partial writes and EAGAIN.
 *
 * Returns: the number of bytes written (== @size on success)
 *
 * Equivalent of: g_output_stream_write_all()
 */
size_t ptx_io_write_all(int fd, const void *data, size_t size);

/* ---- Clipboard (GdkClipboard) ---------------------------------------- */

/**
 * ptx_clipboard_get_default:
 *
 * The system clipboard, shared by the whole application.
 *
 * Returns: (transfer none) (nullable): the clipboard
 *
 * Equivalent of: gdk_display_get_clipboard()
 */
PtxClipboard *ptx_clipboard_get_default(void);

/**
 * ptx_clipboard_get_primary:
 *
 * The primary selection (Linux middle-click paste).
 *
 * Returns: (transfer none) (nullable): the clipboard
 *
 * Equivalent of: gdk_display_get_primary_clipboard()
 */
PtxClipboard *ptx_clipboard_get_primary(void);

/**
 * ptx_clipboard_get_content:
 * @clipboard: (nullable): a `PtxClipboard`
 *
 * Returns: (transfer full) (nullable): the text, NUL-terminated; free with
 *   ptx_bytes_unref()
 *
 * Equivalent of: gdk_clipboard_read_text_async()
 */
void *ptx_clipboard_get_content(PtxClipboard *clipboard);

/**
 * ptx_clipboard_set_content:
 * @clipboard: (nullable): a `PtxClipboard`
 * @text: the text to place on the clipboard
 *
 * Returns: %TRUE on success
 *
 * Equivalent of: gdk_clipboard_set_text()
 */
bool ptx_clipboard_set_content(PtxClipboard *clipboard, const char *text);

/* ---- Input device state (GdkSeat / GdkDevice) ------------------------- */

/**
 * ptx_input_get_modifier_state:
 *
 * The modifier keys held right now, as `PtxModifierType` bits.
 *
 * Returns: the current state
 *
 * Equivalent of: gdk_device_get_modifier_state()
 */
uint32_t ptx_input_get_modifier_state(void);

/* ---- Atomic integers (g_atomic_int_*) -------------------------------- */

/**
 * ptx_atomic_int_set:
 * @value: the integer to write
 * @new_value: the value to store
 *
 * Stores @new_value atomically.
 *
 * Equivalent of: g_atomic_int_set()
 */
void ptx_atomic_int_set(int *value, int new_value);

/**
 * ptx_atomic_int_get:
 * @value: the integer to read
 *
 * Returns: the value, read atomically
 *
 * Equivalent of: g_atomic_int_get()
 */
int ptx_atomic_int_get(const int *value);

/**
 * ptx_atomic_int_exchange:
 * @value: the integer
 * @new_value: the value to store
 *
 * Stores @new_value and returns the previous value.
 *
 * Returns: the previous value
 *
 * Equivalent of: g_atomic_int_exchange() (GLib 2.74)
 */
int ptx_atomic_int_exchange(int *value, int new_value);

/**
 * ptx_atomic_int_add:
 * @value: the integer
 * @delta: the amount to add (may be negative)
 *
 * Adds @delta atomically.
 *
 * Returns: the value before the addition
 *
 * Equivalent of: g_atomic_int_add()
 */
int ptx_atomic_int_add(int *value, int delta);

#endif /* PTX_IO_H */
