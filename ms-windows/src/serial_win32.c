#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "serial.h"
#include "terminal.h"
#include "ptx_error.h"
#include "ptx_platform.h"
#include "win32_compat.h"
#include "win32_pty.h"

/* Path of the attached port, for the window title and logs. Owned here. */
static char *g_serial_path;

static void set_error_msg(PtxError **error, const char *msg) {
    if (error && !*error)
        *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, msg);
}

static void set_error_win32(PtxError **error, const char *what, DWORD code) {
    char *msg = ptx_win32_format_error((unsigned long)code);
    char buf[512];
    snprintf(buf, sizeof(buf), "%s: %s (error %lu)", what,
             msg ? msg : "unknown error", (unsigned long)code);
    free(msg);
    set_error_msg(error, buf);
}

/* Win32 device paths need the \\.\ prefix (required for COM10+ and accepted
 * for COM1-9). Accept an already-prefixed path or a bare "COM4"/"COM4:". */
static wchar_t *serial_device_path(const char *path) {
    if (!path || !*path) return NULL;
    wchar_t *w = ptx_win32_utf8_to_utf16(path);
    if (!w) return NULL;
    if (wcsncmp(w, L"\\\\.\\", 4) == 0 || wcsncmp(w, L"\\\\?\\", 4) == 0)
        return w;

    size_t n = wcslen(w);
    if (n > 0 && w[n - 1] == L':') {
        w[n - 1] = L'\0';
        n--;
    }
    wchar_t *full = malloc((n + 5) * sizeof(wchar_t));
    if (!full) {
        free(w);
        return NULL;
    }
    swprintf(full, n + 5, L"\\\\.\\%ls", w);
    free(w);
    return full;
}

static HANDLE open_serial_handle(const char *path, PtxError **error) {
    wchar_t *wpath = serial_device_path(path);
    if (!wpath) {
        set_error_msg(error, "Out of memory");
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = CreateFileW(wpath, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD err = GetLastError();
    free(wpath);
    if (h == INVALID_HANDLE_VALUE) {
        char what[512];
        snprintf(what, sizeof(what), "open %s", path);
        set_error_win32(error, what, err);
    }
    return h;
}

static BYTE serial_parity_dcb(int parity) {
    switch (parity) {
    case 'e': case 'E': return EVENPARITY;
    case 'o': case 'O': return ODDPARITY;
    default:            return NOPARITY;
    }
}

static const char *serial_parity_name(int parity) {
    switch (parity) {
    case 'e': case 'E': return "even";
    case 'o': case 'O': return "odd";
    default:            return "none";
    }
}

static const char *serial_dcb_parity_name(BYTE parity) {
    switch (parity) {
    case EVENPARITY: return "even";
    case ODDPARITY:  return "odd";
    default:         return "none";
    }
}

static bool configure_handle(HANDLE h, const PtxSerialConfig *cfg,
                             PtxError **error) {
    PtxSerialConfig defaults = { PTX_SERIAL_BAUD_115200, 0, 1, 8, false };
    if (!cfg) cfg = &defaults;

    DWORD baud = cfg->baud ? (DWORD)cfg->baud
                           : (DWORD)PTX_SERIAL_BAUD_115200;
    int data_bits = cfg->data_bits ? cfg->data_bits : 8;
    if (data_bits < 5 || data_bits > 8) data_bits = 8;
    int stop_bits = cfg->stop_bits == 2 ? 2 : 1;
    BYTE parity = serial_parity_dcb(cfg->parity);

    DCB dcb;
    ZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(h, &dcb)) {
        set_error_win32(error, "GetCommState", GetLastError());
        return false;
    }

    dcb.BaudRate = baud;
    dcb.ByteSize = (BYTE)data_bits;
    dcb.Parity = parity;
    dcb.fParity = parity != NOPARITY ? TRUE : FALSE;
    dcb.StopBits = stop_bits == 2 ? TWOSTOPBITS : ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fOutxCtsFlow = cfg->hardware_flow ? TRUE : FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fTXContinueOnXoff = TRUE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fErrorChar = FALSE;
    dcb.fNull = FALSE;
    dcb.fRtsControl = cfg->hardware_flow ? RTS_CONTROL_HANDSHAKE
                                         : RTS_CONTROL_ENABLE;
    dcb.fAbortOnError = FALSE;

    if (!SetCommState(h, &dcb)) {
        set_error_win32(error, "SetCommState", GetLastError());
        return false;
    }
    /* Best effort: the driver may pick its own buffer sizes. */
    SetupComm(h, 8192, 8192);

    /* Immediate-return reads (MAXDWORD / 0 / 0): ReadFile returns whatever is
     * buffered, or 0 bytes when idle, so the reader thread polls without
     * blocking. Writes get a bounded timeout so a stalled peer cannot wedge
     * the UI thread forever. */
    COMMTIMEOUTS to;
    ZeroMemory(&to, sizeof(to));
    to.ReadIntervalTimeout = MAXDWORD;
    to.ReadTotalTimeoutMultiplier = 0;
    to.ReadTotalTimeoutConstant = 0;
    to.WriteTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant = 5000;
    if (!SetCommTimeouts(h, &to)) {
        set_error_win32(error, "SetCommTimeouts", GetLastError());
        return false;
    }

    if (ptx_debug_enabled("serial")) {
        DCB got;
        ZeroMemory(&got, sizeof(got));
        got.DCBlength = sizeof(got);
        if (GetCommState(h, &got)) {
            ptx_debug("serial: configured baud=%lu db=%d parity=%s stop=%d "
                      "flow=%s -> driver kept baud=%lu db=%u parity=%s "
                      "stop=%d flow=%s",
                      (unsigned long)baud, data_bits,
                      serial_parity_name(cfg->parity), stop_bits,
                      cfg->hardware_flow ? "rtscts" : "none",
                      (unsigned long)got.BaudRate, (unsigned)got.ByteSize,
                      serial_dcb_parity_name(got.Parity),
                      got.StopBits == TWOSTOPBITS ? 2 : 1,
                      (got.fOutxCtsFlow &&
                       got.fRtsControl == RTS_CONTROL_HANDSHAKE)
                          ? "rtscts" : "none");
        }
    }
    return true;
}

/* ---- public API ----------------------------------------------------- */

bool ptx_serial_configure(int fd, const PtxSerialConfig *cfg,
                          PtxError **error) {
    if (fd < 0) {
        set_error_msg(error, "invalid descriptor");
        return false;
    }
    intptr_t osfh = _get_osfhandle(fd);
    if (osfh == -1) {
        set_error_msg(error, "invalid descriptor");
        return false;
    }
    return configure_handle((HANDLE)osfh, cfg, error);
}

bool ptx_serial_read_config(int fd, PtxSerialConfig *out) {
    if (fd < 0 || !out) return false;
    intptr_t osfh = _get_osfhandle(fd);
    if (osfh == -1) return false;

    DCB dcb;
    ZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState((HANDLE)osfh, &dcb)) return false;

    memset(out, 0, sizeof(*out));
    switch (dcb.BaudRate) {
    case 9600:    out->baud = PTX_SERIAL_BAUD_9600; break;
    case 19200:   out->baud = PTX_SERIAL_BAUD_19200; break;
    case 38400:   out->baud = PTX_SERIAL_BAUD_38400; break;
    case 57600:   out->baud = PTX_SERIAL_BAUD_57600; break;
    case 115200:  out->baud = PTX_SERIAL_BAUD_115200; break;
    case 230400:  out->baud = PTX_SERIAL_BAUD_230400; break;
    case 460800:  out->baud = PTX_SERIAL_BAUD_460800; break;
    case 921600:  out->baud = PTX_SERIAL_BAUD_921600; break;
    case 1000000: out->baud = PTX_SERIAL_BAUD_1000000; break;
    case 2000000: out->baud = PTX_SERIAL_BAUD_2000000; break;
    default:      out->baud = 0; break;
    }
    out->data_bits = (int)dcb.ByteSize;
    out->parity = dcb.Parity == EVENPARITY ? 'e' :
                  dcb.Parity == ODDPARITY ? 'o' : 0;
    out->stop_bits = dcb.StopBits == TWOSTOPBITS ? 2 : 1;
    out->hardware_flow = dcb.fOutxCtsFlow &&
                         dcb.fRtsControl == RTS_CONTROL_HANDSHAKE;
    return true;
}

/* Toolkit open/close used by --serial-info. The CRT descriptor keeps the
 * HANDLE alive until ptx_io_close() calls _close(). */
int ptx_io_open(const char *host, PtxError **error) {
    HANDLE h = open_serial_handle(host, error);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY | _O_RDWR);
    if (fd < 0) {
        CloseHandle(h);
        set_error_msg(error, "cannot wrap serial handle as a descriptor");
        return -1;
    }
    return fd;
}

void ptx_io_close(int fd) {
    if (fd >= 0) _close(fd);
}

bool serial_attach(TerminalApp *app, const char *path,
                   const PtxSerialConfig *cfg, PtxError **error) {
    if (!app || !path) {
        set_error_msg(error, "no serial path");
        return false;
    }

    HANDLE h = open_serial_handle(path, error);
    if (h == INVALID_HANDLE_VALUE) {
        if (ptx_debug_enabled("serial"))
            ptx_debug("serial: open %s failed", path);
        return false;
    }
    if (!configure_handle(h, cfg, error)) {
        CloseHandle(h);
        return false;
    }
    if (ptx_debug_enabled("serial"))
        ptx_debug("serial: attached %s", path);

    PtxPty *pty = ptx_pty_from_serial(h);
    if (!pty) {
        set_error_msg(error, "Out of memory");
        CloseHandle(h);
        return false;
    }

    free(g_serial_path);
    g_serial_path = ptx_platform_strdup(path);

    app->pty = pty;
    app->serial_mode = true;
    app->read_thread = terminal_start_reader(app);
    if (!app->read_thread) {
        set_error_msg(error, "cannot start the reader thread");
        ptx_pty_free(pty);
        app->pty = NULL;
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
