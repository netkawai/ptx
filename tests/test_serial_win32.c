/*
 * Windows serial backend tests.
 *
 * Uses the virtual null-modem COM pair (default COM4 for ptx, COM3 for the
 * loopback peer; override with PTX_TEST_SERIAL_PORT / PTX_TEST_SERIAL_PEER).
 * When the ports are not present the hardware-dependent part is skipped.
 *
 * Pinned behaviour:
 *   - baud parsing accepts exactly the supported rates,
 *   - ptx_serial_configure / ptx_serial_read_config round-trip the DCB
 *     (baud, data bits, parity, stop bits, RTS/CTS) on a real COM port,
 *   - serial_attach() opens COM4, starts the reader thread, and data written
 *     with terminal_write() is echoed by COM3 back into the libvterm screen,
 *   - terminal_free() tears the session down and serial_cleanup() clears the
 *     described path,
 *   - a missing device fails cleanly.
 */
#undef NDEBUG
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include <vterm.h>

#include "app.h"
#include "ptx.h"
#include "serial.h"
#include "terminal.h"

/* ---- Win32 peer loopback (the serial_echo.exe role) ----------------- */

static BYTE parity_to_dcb(int parity) {
    switch (parity) {
    case 'e': case 'E': return EVENPARITY;
    case 'o': case 'O': return ODDPARITY;
    default:            return NOPARITY;
    }
}

static HANDLE open_peer_port(const char *port, const PtxSerialConfig *cfg) {
    int n = MultiByteToWideChar(CP_UTF8, 0, port, -1, NULL, 0);
    if (n <= 0 || n > 120) return INVALID_HANDLE_VALUE;
    wchar_t wport[128];
    if (MultiByteToWideChar(CP_UTF8, 0, port, -1, wport, 128) <= 0)
        return INVALID_HANDLE_VALUE;
    size_t len = wcslen(wport);
    if (len > 0 && wport[len - 1] == L':') wport[len - 1] = L'\0';

    wchar_t path[160];
    if (wcsncmp(wport, L"\\\\.\\", 4) == 0)
        swprintf(path, sizeof(path) / sizeof(path[0]), L"%ls", wport);
    else
        swprintf(path, sizeof(path) / sizeof(path[0]), L"\\\\.\\%ls", wport);

    HANDLE h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;

    DCB dcb;
    ZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(h, &dcb)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    DWORD baud = cfg && cfg->baud ? (DWORD)cfg->baud : 115200;
    int data_bits = cfg && cfg->data_bits ? cfg->data_bits : 8;
    int stop_bits = cfg && cfg->stop_bits == 2 ? 2 : 1;
    BYTE parity = parity_to_dcb(cfg ? cfg->parity : 0);
    bool flow = cfg ? cfg->hardware_flow : false;

    dcb.BaudRate = baud;
    dcb.ByteSize = (BYTE)data_bits;
    dcb.Parity = parity;
    dcb.fParity = parity != NOPARITY ? TRUE : FALSE;
    dcb.StopBits = stop_bits == 2 ? TWOSTOPBITS : ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fOutxCtsFlow = flow ? TRUE : FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fTXContinueOnXoff = TRUE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fErrorChar = FALSE;
    dcb.fNull = FALSE;
    dcb.fRtsControl = flow ? RTS_CONTROL_HANDSHAKE : RTS_CONTROL_ENABLE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(h, &dcb)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }

    COMMTIMEOUTS to;
    ZeroMemory(&to, sizeof(to));
    to.ReadIntervalTimeout = MAXDWORD;
    to.ReadTotalTimeoutMultiplier = 0;
    to.ReadTotalTimeoutConstant = 0;
    to.WriteTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant = 5000;
    if (!SetCommTimeouts(h, &to)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

typedef struct {
    HANDLE handle;
    volatile LONG stop;
    volatile LONG echoed;
} Peer;

static int peer_worker(void *data) {
    Peer *peer = data;
    unsigned char buf[4096];
    while (InterlockedCompareExchange(&peer->stop, 0, 0) == 0) {
        DWORD n = 0;
        if (!ReadFile(peer->handle, buf, sizeof(buf), &n, NULL))
            break;
        if (n == 0) {
            ptx_usleep(1000);
            continue;
        }
        DWORD off = 0;
        while (off < n) {
            DWORD wrote = 0;
            if (!WriteFile(peer->handle, buf + off, n - off, &wrote, NULL) ||
                wrote == 0)
                break;
            off += wrote;
        }
        InterlockedAdd(&peer->echoed, (LONG)off);
    }
    return 0;
}

/* ---- vterm helpers -------------------------------------------------- */

static void app_init(TerminalApp *app) {
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->rows = 6;
    app->cols = 60;
    app->scrollback_limit = 100;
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

static bool row_contains(TerminalApp *app, int row, const char *needle) {
    char line[512];
    int cols = app->cols;
    if (cols > (int)sizeof(line) - 1) cols = (int)sizeof(line) - 1;
    ptx_mutex_lock(app->vterm_lock);
    for (int col = 0; col < cols; col++) {
        VTermScreenCell cell;
        memset(&cell, 0, sizeof(cell));
        vterm_screen_get_cell(app->vts, (VTermPos){ row, col }, &cell);
        uint32_t cp = cell.chars[0];
        line[col] = (cp >= 0x20 && cp < 0x7f) ? (char)cp : ' ';
    }
    ptx_mutex_unlock(app->vterm_lock);
    line[cols] = '\0';
    return strstr(line, needle) != NULL;
}

static bool wait_for(TerminalApp *app, const char *needle, int timeout_ms) {
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 20) {
        for (int row = 0; row < app->rows; row++) {
            if (row_contains(app, row, needle)) return true;
        }
        ptx_usleep(20 * 1000);
    }
    return false;
}

/* ---- tests ---------------------------------------------------------- */

static void test_baud_parse(void) {
    assert(ptx_serial_baud_from_string("9600")   == PTX_SERIAL_BAUD_9600);
    assert(ptx_serial_baud_from_string("115200") == PTX_SERIAL_BAUD_115200);
    assert(ptx_serial_baud_from_string("921600") == PTX_SERIAL_BAUD_921600);
    assert(ptx_serial_baud_from_string("2000000") == PTX_SERIAL_BAUD_2000000);
    assert(ptx_serial_baud_from_string("1200")   == 0);
    assert(ptx_serial_baud_from_string("fast")   == 0);
    assert(ptx_serial_baud_from_string("")       == 0);
    assert(ptx_serial_baud_from_string(NULL)     == 0);
    printf("  baud parsing: ok\n");
}

static void test_missing_device(void) {
    TerminalApp app;
    app_init(&app);

    PtxError *error = NULL;
    assert(!serial_attach(&app, "\\\\.\\PTX_NO_SUCH_PORT", NULL, &error));
    assert(error != NULL);
    ptx_error_free(error);
    assert(app.pty == NULL);
    assert(app.read_thread == NULL);

    app_free(&app);
    printf("  missing device fails cleanly: ok\n");
}

static void test_dcb_matrix(const char *port, const char *peer_port) {
    HANDLE peer = open_peer_port(peer_port, NULL);
    assert(peer != INVALID_HANDLE_VALUE);

    PtxError *error = NULL;
    int fd = ptx_io_open(port, &error);
    if (fd < 0) {
        fprintf(stderr, "open %s failed: %s\n", port,
                error ? ptx_error_get_message(error) : "unknown error");
        ptx_error_free(error);
        CloseHandle(peer);
        assert(0);
    }

    /* NULL selects raw 8N1 @ 115200, no flow control. */
    assert(ptx_serial_configure(fd, NULL, NULL));
    PtxSerialConfig got;
    assert(ptx_serial_read_config(fd, &got));
    assert(got.baud == PTX_SERIAL_BAUD_115200);
    assert(got.data_bits == 8);
    assert(got.parity == 0);
    assert(got.stop_bits == 1);
    assert(!got.hardware_flow);

    struct {
        PtxSerialBaud baud;
        bool hw;
        int data_bits;
        int parity;
        int stop_bits;
        const char *label;
    } cases[] = {
        { PTX_SERIAL_BAUD_115200,  false, 8, 0,   1, "115200 8N1, no flow" },
        { PTX_SERIAL_BAUD_115200,  true,  8, 0,   1, "115200 8N1, RTS/CTS" },
        { PTX_SERIAL_BAUD_115200,  false, 7, 'e', 1, "115200 7E1, no flow" },
        { PTX_SERIAL_BAUD_9600,    false, 7, 'o', 1, "9600 7O1, no flow" },
        { PTX_SERIAL_BAUD_115200,  false, 8, 0,   2, "115200 8N2, no flow" },
        { PTX_SERIAL_BAUD_2000000, false, 8, 0,   1, "2000000 8N1, no flow" },
        { PTX_SERIAL_BAUD_2000000, true,  8, 0,   1, "2000000 8N1, RTS/CTS" },
        { PTX_SERIAL_BAUD_2000000, false, 7, 'e', 1, "2000000 7E1, no flow" },
        { PTX_SERIAL_BAUD_2000000, true,  7, 'e', 1, "2000000 7E1, RTS/CTS" },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        PtxSerialConfig want = {
            cases[i].baud, cases[i].parity, cases[i].stop_bits,
            cases[i].data_bits, cases[i].hw
        };
        assert(ptx_serial_configure(fd, &want, NULL));
        assert(ptx_serial_read_config(fd, &got));
        assert(got.baud == cases[i].baud);
        assert(got.data_bits == cases[i].data_bits);
        assert(got.parity == cases[i].parity);
        assert(got.stop_bits == cases[i].stop_bits);
        assert(got.hardware_flow == cases[i].hw);
        printf("  dcb %-24s baud=%d db=%d parity=%c stop=%d flow=%s\n",
               cases[i].label, got.baud, got.data_bits,
               got.parity ? got.parity : '-', got.stop_bits,
               got.hardware_flow ? "rtscts" : "none");
    }

    ptx_io_close(fd);
    CloseHandle(peer);
}

static void run_echo_case(const char *port, const char *peer_port,
                          const PtxSerialConfig *cfg, const char *text) {
    HANDLE peer_handle = open_peer_port(peer_port, cfg);
    assert(peer_handle != INVALID_HANDLE_VALUE);

    Peer peer = { peer_handle, 0, 0 };
    PtxThread *peer_thread = ptx_thread_new("serial-peer", peer_worker, &peer);
    assert(peer_thread != NULL);

    TerminalApp app;
    app_init(&app);
    PtxError *error = NULL;
    bool attached = serial_attach(&app, port, cfg, &error);
    if (!attached) {
        fprintf(stderr, "attach %s failed: %s\n", port,
                error ? ptx_error_get_message(error) : "unknown error");
        ptx_error_free(error);
    }
    assert(attached);
    assert(strcmp(serial_describe(), port) == 0);
    assert(app.pty != NULL);
    assert(app.read_thread != NULL);

    terminal_write(&app, text, strlen(text));
    bool ok = wait_for(&app, text, 3000);
    if (!ok) {
        fprintf(stderr, "FAIL: \"%s\" did not echo to the screen\n", text);
        for (int row = 0; row < app.rows; row++) {
            char line[512];
            int cols = app.cols;
            ptx_mutex_lock(app.vterm_lock);
            for (int col = 0; col < cols; col++) {
                VTermScreenCell cell;
                memset(&cell, 0, sizeof(cell));
                vterm_screen_get_cell(app.vts, (VTermPos){ row, col }, &cell);
                uint32_t cp = cell.chars[0];
                line[col] = (cp >= 0x20 && cp < 0x7f) ? (char)cp : ' ';
            }
            ptx_mutex_unlock(app.vterm_lock);
            line[cols] = '\0';
            fprintf(stderr, "  row %d: \"%s\"\n", row, line);
        }
    }
    assert(ok);
    assert(ptx_traffic_tx(&app) == (int)strlen(text));
    assert(ptx_traffic_rx(&app) > 0);

    app_free(&app);
    assert(app.pty == NULL);

    InterlockedExchange(&peer.stop, 1);
    ptx_thread_join(peer_thread);
    CloseHandle(peer_handle);
    printf("  echo %-20s tx=%zu echoed=%ld: ok\n", text, strlen(text),
           (long)peer.echoed);
}

static void test_serial_cleanup(void) {
    serial_cleanup();
    assert(serial_describe() == NULL);
    serial_cleanup();
    printf("  cleanup: ok\n");
}

int main(void) {
    const char *port = getenv("PTX_TEST_SERIAL_PORT");
    const char *peer_port = getenv("PTX_TEST_SERIAL_PEER");
    if (!port || !*port) port = "COM4";
    if (!peer_port || !*peer_port) peer_port = "COM3";

    printf("test_serial_win32 (%s <-> %s)\n", port, peer_port);
    test_baud_parse();
    test_missing_device();

    HANDLE probe = open_peer_port(port, NULL);
    if (probe == INVALID_HANDLE_VALUE) {
        printf("  %s not present; hardware tests skipped\n", port);
        return 0;
    }
    CloseHandle(probe);
    probe = open_peer_port(peer_port, NULL);
    if (probe == INVALID_HANDLE_VALUE) {
        printf("  %s not present; hardware tests skipped\n", peer_port);
        return 0;
    }
    CloseHandle(probe);

    test_dcb_matrix(port, peer_port);

    PtxSerialConfig c8n1 = { PTX_SERIAL_BAUD_115200, 0, 1, 8, false };
    PtxSerialConfig c7e1 = { PTX_SERIAL_BAUD_115200, 'e', 1, 7, false };
    PtxSerialConfig c2m  = { PTX_SERIAL_BAUD_2000000, 0, 1, 8, false };
    PtxSerialConfig crts = { PTX_SERIAL_BAUD_115200, 0, 1, 8, true };
    run_echo_case(port, peer_port, &c8n1, "Hello ptx");
    run_echo_case(port, peer_port, &c7e1, "Hello ptx 7E1");
    run_echo_case(port, peer_port, &c2m,  "Hello ptx 2M");
    run_echo_case(port, peer_port, &crts, "Hello ptx RTSCTS");

    test_serial_cleanup();
    printf("all windows serial tests passed\n");
    return 0;
}
