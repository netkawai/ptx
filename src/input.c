#include "input.h"
#include "buffer.h"
#include "ptx.h"
#include "ptx_input.h"
#include "scrollbar.h"
#include "selection.h"
#include "terminal.h"

#include <string.h>

void mouse_to_cell(TerminalApp *app, float mx, float my, int *row, int *col) {
    int start = app->sb.len - viewport_offset(app);
    if (start < 0) start = 0;
    *row = start + (app->glyph_h > 0 ? (int)(my / app->glyph_h) : 0);
    *col = app->glyph_w > 0 ? (int)(mx / app->glyph_w) : 0;
}

void scroll_view_wheel(TerminalApp *app, PtxScrollDirection direction,
                       float delta) {
    PtxAdjustment *adj = app->vadjustment;
    if (!adj) return;

    /* GTK4 scrolls `min(3 * step, page * 0.9)` per wheel notch, so a wheel
     * tick works on a small page as well as a large one. Usage maps a
     * direction to a value delta: scrolling up moves towards the top
     * (positive value, since value counts lines up from the bottom). */
    double step = 3.0 * ptx_adjustment_get_step_increment(adj);
    double page = ptx_adjustment_get_page_increment(adj) * 0.9;
    if (step > page) step = page;
    if (step < 1.0) step = 1.0;

    double direction_sign = 0.0;
    switch (direction) {
        case PTX_SCROLL_DIRECTION_UP:    direction_sign =  1.0; break;
        case PTX_SCROLL_DIRECTION_DOWN:  direction_sign = -1.0; break;
        case PTX_SCROLL_DIRECTION_LEFT:  direction_sign = -1.0; break;
        case PTX_SCROLL_DIRECTION_RIGHT: direction_sign =  1.0; break;
    }

    /* `delta` (precise scroll, ±) refines the notch; a wheel event without a
     * numeric delta still moves a whole notch. */
    double notches = delta != 0.0f ? (double)delta : 1.0;
    double value = ptx_adjustment_get_value(adj) + direction_sign * notches * step;
    ptx_adjustment_set_value(adj, value);
}

bool handle_key(TerminalApp *app, uint32_t key, uint32_t state) {
    bool ctrl  = state & PTX_MOD_CONTROL;
    bool shift = state & PTX_MOD_SHIFT;
    bool alt   = state & PTX_MOD_ALT;
    bool meta  = state & PTX_MOD_META;

    /* Copy / paste: Ctrl+Shift+C/V (and Cmd+C/V on macOS). */
    if ((ctrl && shift && key == PTX_KEY_c) || (meta && key == PTX_KEY_c)) {
        copy_selection(app);
        return true;
    }
    if ((ctrl && shift && key == PTX_KEY_v) || (meta && key == PTX_KEY_v)) {
        paste_clipboard(app);
        return true;
    }

    /* Shift+PageUp/Down and Shift+Home/End scroll the viewport. */
    if (shift && key == PTX_KEY_PAGE_UP)   { scroll_by(app, app->rows - 1);  return true; }
    if (shift && key == PTX_KEY_PAGE_DOWN) { scroll_by(app, -(app->rows - 1)); return true; }
    if (shift && key == PTX_KEY_HOME)      { scroll_to_start(app);           return true; }
    if (shift && key == PTX_KEY_END)       { scroll_to_end(app);             return true; }

    /* Any other key snaps the view back to the live screen. */
    if (viewport_offset(app) != 0) scroll_to_end(app);

    const char *seq = NULL;
    switch (key) {
        case PTX_KEY_ESCAPE:    seq = "\x1b";     break;
        case PTX_KEY_RETURN:
        case PTX_KEY_KP_ENTER:  seq = "\r";       break;
        case PTX_KEY_BACKSPACE: seq = "\x7f";     break;
        case PTX_KEY_TAB:       seq = "\t";       break;
        case PTX_KEY_UP:        seq = "\x1b[A";   break;
        case PTX_KEY_DOWN:      seq = "\x1b[B";   break;
        case PTX_KEY_RIGHT:     seq = "\x1b[C";   break;
        case PTX_KEY_LEFT:      seq = "\x1b[D";   break;
        case PTX_KEY_HOME:      seq = "\x1b[H";   break;
        case PTX_KEY_END:       seq = "\x1b[F";   break;
        case PTX_KEY_INSERT:    seq = "\x1b[2~";  break;
        case PTX_KEY_DELETE:    seq = "\x1b[3~";  break;
        case PTX_KEY_PAGE_UP:   seq = "\x1b[5~";  break;
        case PTX_KEY_PAGE_DOWN: seq = "\x1b[6~";  break;
        case PTX_KEY_F1:        seq = "\x1bOP";   break;
        case PTX_KEY_F2:        seq = "\x1bOQ";   break;
        case PTX_KEY_F3:        seq = "\x1bOR";   break;
        case PTX_KEY_F4:        seq = "\x1bOS";   break;
        case PTX_KEY_F5:        seq = "\x1b[15~"; break;
        case PTX_KEY_F6:        seq = "\x1b[17~"; break;
        case PTX_KEY_F7:        seq = "\x1b[18~"; break;
        case PTX_KEY_F8:        seq = "\x1b[19~"; break;
        case PTX_KEY_F9:        seq = "\x1b[20~"; break;
        case PTX_KEY_F10:       seq = "\x1b[21~"; break;
        case PTX_KEY_F11:       seq = "\x1b[23~"; break;
        case PTX_KEY_F12:       seq = "\x1b[24~"; break;
        default: break;
    }
    if (seq) {
        if (alt) terminal_write(app, "\x1b", 1);
        terminal_write(app, seq, strlen(seq));
        return true;
    }

    /* Ctrl+<key> control characters (Ctrl+C, Ctrl+D, ...). */
    if (ctrl && !shift && !meta) {
        if (key >= PTX_KEY_a && key <= PTX_KEY_z) {
            char c = (char)(key - PTX_KEY_a + 1);
            terminal_write(app, &c, 1);
            return true;
        }
        switch (key) {
            case PTX_KEY_SPACE:         { char c = 0;  terminal_write(app, &c, 1); return true; }
            case PTX_KEY_AT:            { char c = 0;  terminal_write(app, &c, 1); return true; }
            case PTX_KEY_LEFT_BRACKET:  { char c = 27; terminal_write(app, &c, 1); return true; }
            case PTX_KEY_BACKSLASH:     { char c = 28; terminal_write(app, &c, 1); return true; }
            case PTX_KEY_RIGHT_BRACKET: { char c = 29; terminal_write(app, &c, 1); return true; }
            case PTX_KEY_CARET:         { char c = 30; terminal_write(app, &c, 1); return true; }
            case PTX_KEY_UNDERSCORE:    { char c = 31; terminal_write(app, &c, 1); return true; }
            default: break;
        }
    }

    return false;   /* let the text-input event produce the character */
}
