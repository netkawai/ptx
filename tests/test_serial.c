/*
 * Unit tests for the serial backend (serial.c) and the --serial CLI.
 *
 * No hardware and no QEMU: the tests open a real PTY pair with
 * posix_openpt()/grantpt()/unlockpt(), which is exactly what the QEMU test VM
 * exposes as build/vm/com2.pty. That covers the same syscalls ptx uses on a
 * real UART: open(O_RDWR|O_NOCTTY|O_CLOEXEC), termios, non-blocking read and
 * the reader thread feeding libvterm.
 *
 * Pinned behaviour:
 *   - ptx_serial_baud_from_string accepts exactly the supported rates,
 *   - ptx_serial_configure puts the port into raw 8N1 (no echo, no ICANON),
 *     honours parity/data/stop bits, and leaves VMIN=VTIME=0,
 *   - serial_attach() opens the port, starts the reader and routes what the
 *     guest writes into the libvterm screen (decoded, not byte-per-cell),
 *   - terminal_free() tears the serial session down including the thread,
 *   - host->guest writes go out unchanged,
 *   - ptx_io_open() fails cleanly on a missing device.
 */
#undef NDEBUG
#define _GNU_SOURCE               /* posix_openpt / grantpt / unlockpt / ptsname */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#if defined(__linux__)
#include <pty.h>
#else
#include <util.h>
#endif

#include <vterm.h>

#include "app.h"
#include "ptx.h"
#include "serial.h"
#include "terminal.h"

/* ---- helpers ------------------------------------------------------ */

static int open_pty_pair(int *master, char *slave_name, size_t name_len) {
    int m = posix_openpt(O_RDWR | O_NOCTTY);
    assert(m >= 0);
    assert(grantpt(m) == 0);
    assert(unlockpt(m) == 0);
    const char *name = ptsname(m);
    assert(name != NULL);
    snprintf(slave_name, name_len, "%s", name);
    *master = m;
    return m;
}

static uint32_t cell_at(VTermScreen *vts, int row, int col) {
    VTermScreenCell cell;
    memset(&cell, 0, sizeof(cell));
    vterm_screen_get_cell(vts, (VTermPos){ row, col }, &cell);
    return cell.chars[0];
}

/* Minimal app: only the fields serial_attach()/terminal_free()/the reader
 * thread touch. No window, no renderer, no scrollback. */
static void app_init(TerminalApp *app) {
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->pty_master = -1;
    app->shell_pid = -1;
    app->rows = 6;
    app->cols = 40;
    app->vterm_lock = ptx_mutex_new();
    app->vterm = vterm_new(app->rows, app->cols);
    vterm_set_utf8(app->vterm, 1);
    app->vts = vterm_obtain_screen(app->vterm);
    vterm_screen_set_callbacks(app->vts, &ptx_screen_callbacks, app);
    vterm_screen_enable_altscreen(app->vts, 1);
    vterm_screen_reset(app->vts, 1);
}

static void app_free(TerminalApp *app) {
    terminal_free(app);              /* reader thread + fd */
    vterm_free(app->vterm);
    ptx_mutex_free(app->vterm_lock);
}

/* Poll a screen cell until it holds @want or ~2 s elapse. libvterm is touched
 * under the app's lock, as the render thread would. */
static bool wait_for(TerminalApp *app, int row, int col, uint32_t want) {
    for (int i = 0; i < 400; i++) {
        ptx_mutex_lock(app->vterm_lock);
        uint32_t got = cell_at(app->vts, row, col);
        ptx_mutex_unlock(app->vterm_lock);
        if (got == want) return true;
        ptx_usleep(5000);
    }
    return false;
}

/* ---- tests -------------------------------------------------------- */

static void test_baud_parse(void) {
    assert(ptx_serial_baud_from_string("9600")   == PTX_SERIAL_BAUD_9600);
    assert(ptx_serial_baud_from_string("115200") == PTX_SERIAL_BAUD_115200);
    assert(ptx_serial_baud_from_string("921600") == PTX_SERIAL_BAUD_921600);
    assert(ptx_serial_baud_from_string("1200")   == 0);   /* unsupported */
    assert(ptx_serial_baud_from_string("fast")   == 0);
    assert(ptx_serial_baud_from_string("")       == 0);
    assert(ptx_serial_baud_from_string(NULL)     == 0);
    printf("  baud parsing: ok\n");
}

static void test_configure_raw(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));
    int fd = ptx_io_open(slave, NULL);
    assert(fd >= 0);

    /* Enable echo and canonical mode first so the test proves we turn it off. */
    struct termios noisy;
    assert(tcgetattr(fd, &noisy) == 0);
    noisy.c_lflag |= ECHO | ICANON;
    assert(tcsetattr(fd, TCSANOW, &noisy) == 0);

    assert(ptx_serial_configure(fd, NULL, NULL));

    struct termios tio;
    assert(tcgetattr(fd, &tio) == 0);
    assert((tio.c_lflag & (ECHO | ICANON | ISIG | IEXTEN)) == 0);
    assert((tio.c_iflag & (IXON | ICRNL | ISTRIP)) == 0);
    assert((tio.c_oflag & OPOST) == 0);
    assert((tio.c_cflag & CSIZE) == CS8);
    assert((tio.c_cflag & PARENB) == 0);
    assert((tio.c_cflag & CSTOPB) == 0);
    assert(tio.c_cflag & CLOCAL);
    assert(tio.c_cflag & CREAD);
    assert(tio.c_cc[VMIN] == 0 && tio.c_cc[VTIME] == 0);

    /* Framing is applied when requested. Note: a Linux PTY pins data bits to
     * CS8 and silently drops PARENB/PARODD on read-back, so those are only
     * asserted when the driver keeps them (a real UART does). Stop bits are
     * honoured nowhere the same way, so they are the one we can rely on. */
    PtxSerialConfig even2 = { PTX_SERIAL_BAUD_9600, 'e', 2, 7, false };
    assert(ptx_serial_configure(fd, &even2, NULL));
    assert(tcgetattr(fd, &tio) == 0);
    assert(tio.c_cflag & CSTOPB);
    if ((tio.c_cflag & CSIZE) == CS7) {
        assert(tio.c_cflag & PARENB);
        assert((tio.c_cflag & PARODD) == 0);      /* even parity */
    }

    ptx_io_close(fd);
    close(master);
    printf("  raw 8N1 + framing: ok\n");
}

static void test_attach_reads_guest(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);

    assert(serial_attach(&app, slave, NULL, NULL));
    assert(strcmp(serial_describe(), slave) == 0);
    assert(app.pty_master >= 0);
    assert(app.shell_pid == -1);
    assert(app.read_thread != NULL);

    /* What the "guest" writes on the other end must reach the screen and be
     * decoded (UTF-8 on), not shown as raw bytes. */
    static const char payload[] = "READY\xe2\x94\x80";   /* "READY" + U+2500 */
    assert(write(master, payload, sizeof(payload) - 1) ==
           (ssize_t)(sizeof(payload) - 1));

    assert(wait_for(&app, 0, 0, 'R'));
    assert(wait_for(&app, 0, 4, 'Y'));
    assert(wait_for(&app, 0, 5, 0x2500));

    app_free(&app);                  /* joins the reader, closes the fd */
    close(master);
    printf("  attach + reader -> vterm: ok\n");
}

static void test_attach_missing_device(void) {
    TerminalApp app;
    app_init(&app);

    PtxError *error = NULL;
    assert(!serial_attach(&app, "/nonexistent/ptx0", NULL, &error));
    assert(error != NULL);
    ptx_error_free(error);
    assert(app.pty_master == -1);
    assert(app.read_thread == NULL);

    app_free(&app);
    printf("  missing device fails cleanly: ok\n");
}

static void test_attach_writes_host(void) {
    /* Smoke the host->guest direction through the same fd the app writes to. */
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);
    assert(serial_attach(&app, slave, NULL, NULL));

    terminal_write(&app, "ping\r", 5);

    char buf[8] = { 0 };
    ssize_t total = 0;
    while (total < 5) {
        ssize_t n = read(master, buf + total, (size_t)(5 - total));
        assert(n > 0);
        total += n;
    }
    assert(memcmp(buf, "ping\r", 5) == 0);

    app_free(&app);
    close(master);
    printf("  host -> guest write: ok\n");
}

typedef struct {
    int fd;
    char *buf;
    size_t want;
    size_t got;
} Drain;

static int drain_worker(void *data) {
    Drain *d = data;
    while (d->got < d->want) {
        ssize_t n = read(d->fd, d->buf + d->got, d->want - d->got);
        if (n > 0) d->got += (size_t)n;
        else ptx_usleep(1000);
    }
    return 0;
}

/* The UART matrix: 115200 and 2 Mbps, RTS/CTS on and off, 8N1 and 7E1.
 * Each case configures a port and reads the termios back. A Linux PTY keeps
 * baud, CRTSCTS and stop bits but pins the byte size to CS8 and drops parity,
 * so the assertions distinguish "what was requested" from "what the device
 * honoured", and the full framing check is skipped only where the PTY is the
 * reason. Run the same via `ptx --serial-info DEV` on a real UART. */
static void test_uart_matrix(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));
    int fd = ptx_io_open(slave, NULL);
    assert(fd >= 0);

    struct {
        PtxSerialBaud baud;
        bool hw;
        int data_bits;
        int parity;
        const char *label;
    } cases[] = {
        { PTX_SERIAL_BAUD_115200,  false, 8, 0,   "115200 8N1, no flow" },
        { PTX_SERIAL_BAUD_115200,  true,  8, 0,   "115200 8N1, RTS/CTS" },
        { PTX_SERIAL_BAUD_115200,  false, 7, 'e', "115200 7E1, no flow" },
        { PTX_SERIAL_BAUD_115200,  true,  7, 'e', "115200 7E1, RTS/CTS" },
        { PTX_SERIAL_BAUD_2000000, false, 8, 0,   "2000000 8N1, no flow" },
        { PTX_SERIAL_BAUD_2000000, true,  8, 0,   "2000000 8N1, RTS/CTS" },
        { PTX_SERIAL_BAUD_2000000, false, 7, 'e', "2000000 7E1, no flow" },
        { PTX_SERIAL_BAUD_2000000, true,  7, 'e', "2000000 7E1, RTS/CTS" },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        PtxSerialConfig want = {
            cases[i].baud, cases[i].parity, 1, cases[i].data_bits, cases[i].hw
        };
        assert(ptx_serial_configure(fd, &want, NULL));

        PtxSerialConfig got;
        assert(ptx_serial_read_config(fd, &got));
        assert(got.baud == cases[i].baud);
        assert(got.hardware_flow == cases[i].hw);
        if (got.data_bits == cases[i].data_bits) {
            assert(got.parity == cases[i].parity);
        }
        printf("  uart %-24s baud=%d flow=%s db=%d parity=%c\n",
               cases[i].label, got.baud, got.hardware_flow ? "hw" : "off",
               got.data_bits, got.parity ? got.parity : '-');
    }

    ptx_io_close(fd);
    close(master);
}

/* 2 Mbps still needs to move bytes: a 200 KiB burst host->guest must arrive
 * intact (a PTY is memory-speed, but this pins the write path and buffering). */
static void test_bulk_at_2mbps(void) {
    int master;
    char slave[128];
    open_pty_pair(&master, slave, sizeof(slave));

    TerminalApp app;
    app_init(&app);
    PtxSerialConfig fast = { PTX_SERIAL_BAUD_2000000, 0, 1, 8, true };
    assert(serial_attach(&app, slave, &fast, NULL));

    /* A write larger than the PTY buffer needs the other end to drain it
     * concurrently, so feed the master side from a thread while the app
     * writes. 200 KiB at 2 Mbps framing settings. */
    size_t size = 200 * 1024;
    char *payload = malloc(size);
    char *rbuf = malloc(size);
    assert(payload && rbuf);
    for (size_t i = 0; i < size; i++) payload[i] = (char)('A' + (i % 26));

    Drain drain = { master, rbuf, size, 0 };
    PtxThread *reader = ptx_thread_new("test-drain", drain_worker, &drain);
    assert(reader != NULL);

    terminal_write(&app, payload, size);

    for (int spin = 0; spin < 5000 && drain.got < size; spin++)
        ptx_usleep(1000);
    ptx_thread_join(reader);

    assert(drain.got == size);
    assert(memcmp(rbuf, payload, size) == 0);

    free(rbuf);
    free(payload);
    app_free(&app);
    close(master);
    printf("  2 Mbps bulk transfer (200 KiB): ok\n");
}

static void test_serial_cleanup(void) {
    serial_cleanup();
    assert(serial_describe() == NULL);
    serial_cleanup();                     /* idempotent */
    printf("  cleanup: ok\n");
}

int main(void) {
    printf("test_serial\n");
    test_baud_parse();
    test_configure_raw();
    test_attach_reads_guest();
    test_attach_missing_device();
    test_attach_writes_host();
    test_uart_matrix();
    test_bulk_at_2mbps();
    test_serial_cleanup();
    printf("all serial tests passed\n");
    return 0;
}
