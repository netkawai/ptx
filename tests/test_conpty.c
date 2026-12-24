/*
 * Windows ConPTY integration test.
 *
 * Spawns the real Windows PowerShell session through PtxPty, sends a command
 * whose echoed input does not contain the expected output marker, waits for
 * the marker to appear on the libvterm screen, resizes the pseudoconsole, and
 * verifies teardown completes.
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <vterm.h>

#include "app.h"
#include "buffer.h"
#include "ptx.h"
#include "terminal.h"

static void app_init(TerminalApp *app) {
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->cursor_visible = 1;
    app->rows = 24;
    app->cols = 80;
    app->vterm_lock = ptx_mutex_new();
    app->vterm = vterm_new(app->rows, app->cols);
    vterm_set_utf8(app->vterm, 1);
    app->vts = vterm_obtain_screen(app->vterm);
    vterm_screen_set_callbacks(app->vts, &ptx_screen_callbacks, app);
    vterm_screen_enable_altscreen(app->vts, 1);
    vterm_screen_reset(app->vts, 1);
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
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 50) {
        for (int row = 0; row < app->rows; row++) {
            if (row_contains(app, row, needle)) return true;
        }
        ptx_usleep(50 * 1000);
    }
    return false;
}

int main(void) {
    TerminalApp app;
    app_init(&app);

    PtxError *error = NULL;
    bool ok = terminal_spawn(&app, &error);
    if (!ok) {
        fprintf(stderr, "terminal_spawn failed: %s\n",
                error ? ptx_error_get_message(error) : "unknown error");
        ptx_error_free(error);
        return 1;
    }

    /* Wait for the PowerShell prompt before sending input. */
    bool ready = wait_for(&app, "PS ", 15000);
    if (!ready) {
        fprintf(stderr, "did not see the PowerShell prompt\n");
        terminal_free(&app);
        return 1;
    }
    const char *command = "Write-Output ('PTX_' + 'CONPTY_OK')\r\n";
    terminal_write(&app, command, strlen(command));

    bool found = wait_for(&app, "PTX_CONPTY_OK", 15000);
    if (!found) {
        fprintf(stderr, "did not see PowerShell output marker\n");
        terminal_free(&app);
        return 1;
    }
    printf("  Windows PowerShell output reached libvterm: ok\n");

    assert(ptx_pty_resize(app.pty, 30, 100, 800, 600));
    app.rows = 30;
    app.cols = 100;
    ptx_mutex_lock(app.vterm_lock);
    vterm_set_size(app.vterm, 30, 100);
    ptx_mutex_unlock(app.vterm_lock);
    printf("  ResizePseudoConsole: ok\n");

    terminal_free(&app);
    vterm_free(app.vterm);
    ptx_mutex_free(app.vterm_lock);
    printf("test_conpty: all ok\n");
    return 0;
}
