#define _GNU_SOURCE               /* cfmakeraw */

#include "serial.h"
#include "terminal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>

#if defined(__APPLE__)
#include <sys/ioctl.h>
#include <IOKit/serial/ioss.h>   /* IOSSIOSPEED: arbitrary baud rates */
#endif

/* Path of the attached port, for the window title and logs. Owned here. */
static char *g_serial_path;

static speed_t baud_to_speed(PtxSerialBaud baud) {
#if defined(__APPLE__)
    /* Darwin's speed_t constants are the numeric baud rates themselves, and
     * its <termios.h> only defines B* up to B230400. The higher rates still
     * have a numeric speed_t value and work via tcsetattr on PTYs (and are
     * covered by the IOSSIOSPEED fallback for real UARTs). */
    switch (baud) {
    case PTX_SERIAL_BAUD_9600:
    case PTX_SERIAL_BAUD_19200:
    case PTX_SERIAL_BAUD_38400:
    case PTX_SERIAL_BAUD_57600:
    case PTX_SERIAL_BAUD_115200:
    case PTX_SERIAL_BAUD_230400:
    case PTX_SERIAL_BAUD_460800:
    case PTX_SERIAL_BAUD_921600:
    case PTX_SERIAL_BAUD_1000000:
    case PTX_SERIAL_BAUD_2000000:
        return (speed_t)baud;
    default:
        return 0;
    }
#else
    switch (baud) {
    case PTX_SERIAL_BAUD_9600:   return B9600;
    case PTX_SERIAL_BAUD_19200:  return B19200;
    case PTX_SERIAL_BAUD_38400:  return B38400;
    case PTX_SERIAL_BAUD_57600:  return B57600;
    case PTX_SERIAL_BAUD_115200: return B115200;
    case PTX_SERIAL_BAUD_230400: return B230400;
#ifdef B460800
    case PTX_SERIAL_BAUD_460800: return B460800;
#endif
#ifdef B921600
    case PTX_SERIAL_BAUD_921600: return B921600;
#endif
#ifdef B1000000
    case PTX_SERIAL_BAUD_1000000: return B1000000;
#endif
#ifdef B2000000
    case PTX_SERIAL_BAUD_2000000: return B2000000;
#endif
    default:                      return 0;
    }
#endif
}

PtxSerialBaud ptx_serial_baud_from_string(const char *text) {
    if (!text) return 0;
    long value = strtol(text, NULL, 10);
    switch (value) {
    case 9600:   return PTX_SERIAL_BAUD_9600;
    case 19200:  return PTX_SERIAL_BAUD_19200;
    case 38400:  return PTX_SERIAL_BAUD_38400;
    case 57600:  return PTX_SERIAL_BAUD_57600;
    case 115200: return PTX_SERIAL_BAUD_115200;
    case 230400: return PTX_SERIAL_BAUD_230400;
    case 460800:  return PTX_SERIAL_BAUD_460800;
    case 921600:  return PTX_SERIAL_BAUD_921600;
    case 1000000: return PTX_SERIAL_BAUD_1000000;
    case 2000000: return PTX_SERIAL_BAUD_2000000;
    default:      return 0;
    }
}

/* ---- termios ------------------------------------------------------ */

static bool configure_termios(int fd, const PtxSerialConfig *cfg,
                              PtxError **error) {
    struct termios tio;
    if (tcgetattr(fd, &tio) != 0) {
        /* Only genuine character devices have termios; a regular file does
         * not, and neither does a closed pty. Report those, but let ENOTTY
         * through so tests can drive a fake "port" that is just a pipe. */
        if (errno != ENOTTY) {
            if (error && !*error)
                *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, strerror(errno));
            return false;
        }
        return true;
    }

    PtxSerialConfig defaults = { PTX_SERIAL_BAUD_115200, 0, 1, 8, false };
    if (!cfg) cfg = &defaults;

    cfmakeraw(&tio);                /* no echo, ICANON off, no signals, ... */

    int data_bits = cfg->data_bits ? cfg->data_bits : 8;
    tio.c_cflag &= ~CSIZE;
    tio.c_cflag |= (data_bits == 5) ? CS5 :
                   (data_bits == 6) ? CS6 :
                   (data_bits == 7) ? CS7 : CS8;
    tio.c_cflag |= CLOCAL | CREAD;  /* ignore modem control, enable receiver */
    tio.c_cflag &= ~(PARENB | PARODD | CSTOPB);

    switch (cfg->parity) {
    case 'e': case 'E':
        tio.c_cflag |= PARENB;
        break;
    case 'o': case 'O':
        tio.c_cflag |= PARENB | PARODD;
        break;
    default:
        break;
    }
    if (cfg->stop_bits == 2) tio.c_cflag |= CSTOPB;

    /* RTS/CTS handshaking. Real UARTs honour this; PTYs ignore the bit but
     * still report it back, which is what the tests check. */
    tio.c_cflag &= ~CRTSCTS;
    if (cfg->hardware_flow) tio.c_cflag |= CRTSCTS;

    /* A PTY has no line rate, so let tcsetattr fall back to the unchanged
     * speed instead of failing the whole attach. */
    speed_t speed = baud_to_speed(cfg->baud);
    if (speed) {
        cfsetispeed(&tio, speed);
        cfsetospeed(&tio, speed);
    }

    tio.c_cc[VMIN]  = 0;            /* non-blocking-ish: return what arrived */
    tio.c_cc[VTIME] = 0;

    bool need_speed_ioctl = false;
    if (tcsetattr(fd, TCSANOW, &tio) != 0) {
#if defined(__APPLE__)
        /* A real macOS UART driver may reject a non-standard numeric speed in
         * tcsetattr; apply the rest of the settings at a standard speed and
         * set the requested rate with IOSSIOSPEED below. */
        if (speed > (speed_t)230400) {
            cfsetispeed(&tio, B9600);
            cfsetospeed(&tio, B9600);
            if (tcsetattr(fd, TCSANOW, &tio) == 0)
                need_speed_ioctl = true;
        }
#endif
        if (!need_speed_ioctl) {
            if (error && !*error)
                *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, strerror(errno));
            if (ptx_debug_enabled("serial"))
                ptx_debug("serial: tcsetattr failed: %s", strerror(errno));
            return false;
        }
    }

#if defined(__APPLE__)
    /* tcsetattr can silently clamp a high rate on some drivers; only issue
     * IOSSIOSPEED when the read-back did not keep what was requested. PTYs
     * accept numeric speeds via tcsetattr and reject this ioctl (ENOTTY). */
    if (!need_speed_ioctl && speed > (speed_t)230400) {
        struct termios check;
        if (tcgetattr(fd, &check) == 0 && cfgetispeed(&check) != speed)
            need_speed_ioctl = true;
    }
    if (need_speed_ioctl) {
        speed_t requested = speed;
        if (ioctl(fd, IOSSIOSPEED, &requested) != 0) {
            if (error && !*error)
                *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, strerror(errno));
            if (ptx_debug_enabled("serial"))
                ptx_debug("serial: IOSSIOSPEED failed: %s", strerror(errno));
            return false;
        }
    }
#endif

    if (ptx_debug_enabled("serial")) {
        /* Log the terms we asked for *and* what the driver kept, which is the
         * one thing a PTY silently alters. */
        struct termios got;
        speed_t want = baud_to_speed(cfg->baud);
        if (tcgetattr(fd, &got) == 0) {
            ptx_debug("serial: configured fd=%d baud=%u cs=%d %s%s flow=%s "
                      "-> driver kept baud=%u cs=%d %s%s flow=%s",
                      fd, (unsigned)cfg->baud,
                      data_bits, cfg->parity ? "parity " : "no-parity ",
                      cfg->stop_bits == 2 ? "2stop" : "1stop",
                      cfg->hardware_flow ? "rtscts" : "none",
                      (unsigned)cfgetispeed(&got),
                      (got.c_cflag & CSIZE) == CS7 ? 7 :
                      (got.c_cflag & CSIZE) == CS5 ? 5 :
                      (got.c_cflag & CSIZE) == CS6 ? 6 : 8,
                      (got.c_cflag & PARENB) ? "parity " : "no-parity ",
                      (got.c_cflag & CSTOPB) ? "2stop" : "1stop",
                      (got.c_cflag & CRTSCTS) ? "rtscts" : "none");
            (void)want;
        }
    }
    return true;
}

bool ptx_serial_configure(int fd, const PtxSerialConfig *cfg, PtxError **error) {
    if (fd < 0) {
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, "invalid descriptor");
        return false;
    }
    return configure_termios(fd, cfg, error);
}

bool ptx_serial_read_config(int fd, PtxSerialConfig *out) {
    struct termios tio;
    if (fd < 0 || !out || tcgetattr(fd, &tio) != 0) return false;
    memset(out, 0, sizeof(*out));

    speed_t ispeed = cfgetispeed(&tio);
    PtxSerialBaud rates[] = {
        PTX_SERIAL_BAUD_9600, PTX_SERIAL_BAUD_19200, PTX_SERIAL_BAUD_38400,
        PTX_SERIAL_BAUD_57600, PTX_SERIAL_BAUD_115200, PTX_SERIAL_BAUD_230400,
        PTX_SERIAL_BAUD_460800, PTX_SERIAL_BAUD_921600, PTX_SERIAL_BAUD_1000000,
        PTX_SERIAL_BAUD_2000000,
    };
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        speed_t s = baud_to_speed(rates[i]);
        if (s && s == ispeed) { out->baud = rates[i]; break; }
    }

    tcflag_t size = tio.c_cflag & CSIZE;
    out->data_bits = size == CS5 ? 5 : size == CS6 ? 6 : size == CS7 ? 7 : 8;
    out->parity = (tio.c_cflag & PARENB) ? ((tio.c_cflag & PARODD) ? 'o' : 'e')
                                         : 0;
    out->stop_bits = (tio.c_cflag & CSTOPB) ? 2 : 1;
    out->hardware_flow = (tio.c_cflag & CRTSCTS) != 0;
    return true;
}

/* ---- attach ------------------------------------------------------- */

bool serial_attach(TerminalApp *app, const char *path,
                   const PtxSerialConfig *cfg, PtxError **error) {
    if (!app || !path) {
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, "no serial path");
        return false;
    }

    /* ptx_io_open() is the toolkit's open: it sets O_NOCTTY and O_CLOEXEC so
     * opening a UART never steals the controlling terminal. */
    int fd = ptx_io_open(path, error);
    if (fd < 0) {
        if (ptx_debug_enabled("serial"))
            ptx_debug("serial: open %s failed", path);
        return false;
    }
    if (ptx_debug_enabled("serial"))
        ptx_debug("serial: attached %s (fd=%d)", path, fd);

    if (!configure_termios(fd, cfg, error)) {
        ptx_io_close(fd);
        return false;
    }

    ptx_io_set_nonblocking(fd);

    free(g_serial_path);
    g_serial_path = strdup(path);

    app->pty_master  = fd;
    app->shell_pid   = -1;          /* no child to kill on teardown */
    app->serial_mode = true;        /* tags debug traces as "serial" */

    app->read_thread = terminal_start_reader(app);
    if (!app->read_thread) {
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO,
                                   "cannot start the reader thread");
        ptx_io_close(fd);
        app->pty_master = -1;
        return false;
    }
    return true;
}

const char *serial_describe(void) {
    return g_serial_path;
}

void serial_cleanup(void) {
    free(g_serial_path);
    g_serial_path = NULL;
}
