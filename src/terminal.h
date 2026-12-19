#ifndef PTX_TERMINAL_H
#define PTX_TERMINAL_H

#include "app.h"

/* Fork the user's shell into a pty and start the reader thread. */
bool terminal_spawn(TerminalApp *app);

/* Start the reader thread on app->pty_master, feeding app->vterm. Shared by
 * the shell backend (terminal_spawn) and the serial backend (serial_attach). */
PtxThread *terminal_start_reader(TerminalApp *app);

/* Write bytes to the child, handling partial writes and EAGAIN. */
void terminal_write(TerminalApp *app, const char *buf, size_t len);

/* Traffic counters (atomic, safe from any thread). */
void ptx_debug_count_rx(TerminalApp *app, size_t n);
void ptx_debug_count_tx(TerminalApp *app, size_t n);
int  ptx_traffic_rx(TerminalApp *app);
int  ptx_traffic_tx(TerminalApp *app);

/* Kill and reap the shell, stop the reader thread and close the pty. */
void terminal_free(TerminalApp *app);

/* libvterm screen callbacks. Register with
 * vterm_screen_set_callbacks(app->vts, &ptx_screen_callbacks, app). */
extern VTermScreenCallbacks ptx_screen_callbacks;

#endif /* PTX_TERMINAL_H */
