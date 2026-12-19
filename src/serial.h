#ifndef PTX_SERIAL_H
#define PTX_SERIAL_H

#include "app.h"

/*
 * Serial-port backend.
 *
 * ptx can either run a shell on a freshly forked pty (terminal_spawn()) or
 * talk to an existing serial device -- a real UART, a USB adapter, or a
 * host PTY such as build/vm/com2.pty from the QEMU test VM. Both paths share
 * TerminalApp::pty_master, TerminalApp::read_thread and the libvterm screen,
 * so everything above this file (render, input, scrollback) is unchanged.
 */

/* Baud rates the app accepts, mapped onto the platform speed codes. */
typedef enum {
    PTX_SERIAL_BAUD_9600    = 9600,
    PTX_SERIAL_BAUD_19200   = 19200,
    PTX_SERIAL_BAUD_38400   = 38400,
    PTX_SERIAL_BAUD_57600   = 57600,
    PTX_SERIAL_BAUD_115200  = 115200,
    PTX_SERIAL_BAUD_230400  = 230400,
    PTX_SERIAL_BAUD_460800  = 460800,
    PTX_SERIAL_BAUD_921600  = 921600,
    PTX_SERIAL_BAUD_1000000 = 1000000,
    PTX_SERIAL_BAUD_2000000 = 2000000,
} PtxSerialBaud;

/* Options for a serial session. Zero defaults to raw 8N1 at 115200 with no
 * flow control. */
typedef struct {
    PtxSerialBaud baud;      /* 0 -> PTX_SERIAL_BAUD_115200 */
    int parity;              /* 0 none, 'e' even, 'o' odd (either case) */
    int stop_bits;           /* 1 or 2; 0 -> 1 */
    int data_bits;           /* 5..8; 0 -> 8 */
    bool hardware_flow;      /* CRTSCTS: RTS/CTS handshaking */
} PtxSerialConfig;

/**
 * ptx_serial_configure:
 * @fd: an open serial descriptor, typically from ptx_io_open()
 * @cfg: (nullable): port settings; NULL selects raw 8N1 @ 115200
 * @error: return location for a PtxError, or NULL
 *
 * Puts @fd into raw mode (no echo, no line discipline, no signal
 * translation), which is what an ANSI terminal stream needs on both a real
 * UART and a PTY. The baud rate is ignored gracefully where the device does
 * not support it (PTYs).
 *
 * Returns: %TRUE on success
 */
bool ptx_serial_configure(int fd, const PtxSerialConfig *cfg, PtxError **error);

/**
 * ptx_serial_baud_from_string:
 * @text: a decimal baud rate, e.g. "115200"
 *
 * Parses a baud rate, rejecting values the app does not support.
 *
 * Returns: the rate as a PtxSerialBaud, or 0 if unsupported
 */
PtxSerialBaud ptx_serial_baud_from_string(const char *text);

/**
 * serial_attach:
 * @app: the application whose vterm/screen session should receive the data
 * @path: device to attach
 * @cfg: (nullable): port settings
 * @error: return location for a PtxError, or NULL
 *
 * Opens @path and starts the reader thread that feeds TerminalApp::vterm.
 * Replaces terminal_spawn() for serial mode; tear down with terminal_free().
 *
 * Returns: %TRUE if the port was opened and the reader started
 */
bool serial_attach(TerminalApp *app, const char *path,
                   const PtxSerialConfig *cfg, PtxError **error);

/**
 * ptx_serial_read_config:
 * @fd: an open serial descriptor
 * @out: (out): receives what the driver actually applied
 *
 * Reads the live termios back into @out. Values a device silently normalises
 * (a PTY pins CS8 and drops PARENB) are reported as the device sees them, so
 * callers can tell "set" from "honoured".
 *
 * Returns: %TRUE if termios could be read
 */
bool ptx_serial_read_config(int fd, PtxSerialConfig *out);

/** Path of the attached port, or NULL before serial_attach() has run. */
const char *serial_describe(void);

/** Release the cached path. Safe to call more than once. */
void serial_cleanup(void);

#endif /* PTX_SERIAL_H */
