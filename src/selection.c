#include "selection.h"
#include "buffer.h"
#include "ptx.h"
#include "strutil.h"
#include "terminal.h"

#include <stdlib.h>
#include <string.h>

void sel_normalize(TerminalApp *app, int *sr, int *sc, int *er, int *ec) {
    *sr = app->sel_start_row; *sc = app->sel_start_col;
    *er = app->sel_end_row;   *ec = app->sel_end_col;
    if (*sr > *er || (*sr == *er && *sc > *ec)) {
        int tr = *sr, tc = *sc;
        *sr = *er; *sc = *ec;
        *er = tr;  *ec = tc;
    }
}

bool cell_selected(TerminalApp *app, int row, int col) {
    if (!app->has_selection) return false;
    int sr, sc, er, ec;
    sel_normalize(app, &sr, &sc, &er, &ec);
    if (row < sr || row > er) return false;
    if (row == sr && col < sc) return false;
    if (row == er && col > ec) return false;
    return true;
}

void copy_selection(TerminalApp *app) {
    if (!app->has_selection) return;

    int sr, sc, er, ec;
    sel_normalize(app, &sr, &sc, &er, &ec);

    StrBuf out = {0};
    for (int row = sr; row <= er; row++) {
        int width = row_width(app, row);
        int c0 = (row == sr) ? sc : 0;
        int c1 = (row == er) ? ec : width - 1;
        if (c1 >= width) c1 = width - 1;

        StrBuf line = {0};
        for (int col = c0; col <= c1; col++) {
            SbCell cell;
            /* combined_get_cell() takes the vterm lock itself. */
            if (!combined_get_cell(app, row, col, &cell)) continue;
            if (cell.width == 0) continue;         /* wide-char continuation */
            if (cell.chars[0] == 0) { strbuf_append(&line, " ", 1); continue; }
            char enc[4];
            for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; i++) {
                int n = utf8_encode(cell.chars[i], enc);
                if (n > 0) strbuf_append(&line, enc, (size_t)n);
            }
        }
        /* Trim trailing spaces, as terminals conventionally do. */
        while (line.len > 0 && line.data[line.len - 1] == ' ')
            line.data[--line.len] = '\0';

        if (line.len > 0) strbuf_append(&out, line.data, line.len);
        if (row < er) strbuf_append(&out, "\n", 1);
        free(line.data);
    }

    if (out.len > 0) {
        ptx_clipboard_set_content(ptx_clipboard_get_default(), out.data);
        ptx_clipboard_set_content(ptx_clipboard_get_primary(), out.data);
    }
    free(out.data);
}

void paste_clipboard(TerminalApp *app) {
    void *content = ptx_clipboard_get_content(ptx_clipboard_get_default());
    if (!content) return;

    size_t n = 0;
    const char *text = ptx_bytes_get_data(content, &n);
    if (text && n > 0) {
        /* Normalise line endings according to [ptx] paste-newline. The
         * default (CR) is what a line-oriented terminal wants for "Enter".
         * Windows clipboards commonly contain CRLF; treat CRLF as one line
         * break rather than turning it into "\r\r" (two Enters). */
        char *copy = malloc(n);
        if (copy) {
            size_t out = 0;
            for (size_t i = 0; i < n; i++) {
                char c = text[i];
                switch (app->paste_newline) {
                case PTX_PASTE_AS_IS:
                    copy[out++] = c;
                    break;
                case PTX_PASTE_LF:
                    if (c != '\r') copy[out++] = c;
                    break;
                case PTX_PASTE_CR:
                default:
                    if (c == '\r') {
                        if (i + 1 < n && text[i + 1] == '\n') i++;
                        copy[out++] = '\r';
                    } else if (c == '\n') {
                        copy[out++] = '\r';
                    } else {
                        copy[out++] = c;
                    }
                    break;
                }
            }
            terminal_write(app, copy, out);
            free(copy);
        }
    }
    ptx_bytes_unref(content);
    scroll_to_end(app);
}
