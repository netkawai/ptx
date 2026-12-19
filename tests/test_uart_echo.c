/*
 * End-to-end UART echo test: type characters on the host side, read them back
 * from the libvterm screen -- the same path ptx uses for --serial.
 *
 *   host writes -> com2.pty -> guest /dev/ttyS1 -> guest echo loop
 *              -> back to com2.pty -> reader thread -> vterm screen cells
 *
 * It builds the session exactly as ptx does (serial_attach + reader thread +
 * vterm screen), then asserts the typed text appears in the screen buffer.
 * Run it against the guest echo loop:
 *
 *   PTX_DEBUG=serial tests/test_uart_echo build/vm/com2.pty "Hello ptx"
 *
 * With PTX_DEBUG=serial every byte is hexdumped as it crosses the port.
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <vterm.h>

#include "app.h"
#include "ptx.h"
#include "serial.h"
#include "terminal.h"

static uint32_t cell_at(VTermScreen *vts, int row, int col) {
    VTermScreenCell cell;
    memset(&cell, 0, sizeof(cell));
    vterm_screen_get_cell(vts, (VTermPos){ row, col }, &cell);
    return cell.chars[0];
}

/* Read one row of the screen into a plain string (trailing blanks trimmed). */
static void read_row(TerminalApp *app, int row, char *out, size_t cap) {
    size_t n = 0;
    ptx_mutex_lock(app->vterm_lock);
    for (int col = 0; col < app->cols && n + 1 < cap; col++) {
        uint32_t ch = cell_at(app->vts, row, col);
        out[n++] = (ch && ch < 0x80) ? (char)ch : ' ';
    }
    ptx_mutex_unlock(app->vterm_lock);
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = '\0';
}

int main(int argc, char *argv[]) {
    const char *path = argc > 1 ? argv[1] : "build/vm/com2.pty";
    const char *text = argc > 2 ? argv[2] : "Hello ptx";

    PtxError *error = NULL;
    TerminalApp app = { .running = true };
    app.rows = 6;
    app.cols = 60;
    app.pty_master = -1;
    app.shell_pid = -1;
    app.scrollback_limit = 100;
    app.vterm_lock = ptx_mutex_new();
    app.vterm = vterm_new(app.rows, app.cols);
    vterm_set_utf8(app.vterm, 1);
    app.vts = vterm_obtain_screen(app.vterm);
    vterm_screen_set_callbacks(app.vts, &ptx_screen_callbacks, &app);
    vterm_screen_reset(app.vts, 1);

    if (!serial_attach(&app, path, NULL, &error)) {
        fprintf(stderr, "attach %s failed: %s\n", path,
                error ? ptx_error_get_message(error) : "?");
        return 2;
    }
    printf("attached %s; sending %zu chars\n", path, strlen(text));

    /* "Type" the characters: exactly what a key event does. */
    terminal_write(&app, text, strlen(text));

    /* Wait for the echo to come back and reach the screen. */
    int ok = 0;
    for (int i = 0; i < 300; i++) {
        char row[128];
        read_row(&app, 0, row, sizeof(row));
        if (strstr(row, text)) { ok = 1; break; }
        ptx_usleep(10000);
    }

    char row[128];
    read_row(&app, 0, row, sizeof(row));
    printf("screen row 0: \"%s\"\n", row);
    printf("traffic: tx=%d rx=%d bytes\n", ptx_traffic_tx(&app),
           ptx_traffic_rx(&app));

    terminal_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);

    if (!ok) {
        fprintf(stderr, "FAIL: \"%s\" did not appear on the screen\n", text);
        return 1;
    }
    printf("OK: \"%s\" reached the ptx screen\n", text);
    return 0;
}
