#ifndef PTX_INPUT_H
#define PTX_INPUT_H

#include "app.h"
#include "ptx.h"
#include "ptx_input.h"

/* Map a window-space mouse position to a combined-buffer row/col. */
void mouse_to_cell(TerminalApp *app, float mx, float my, int *row, int *col);

/* Scroll the viewport by one notch in @direction (GdkScrollDirection).
 * Uses GTK4's wheel step of min(3 * step, page * 0.9). */
void scroll_view_wheel(TerminalApp *app, PtxScrollDirection direction,
                       float delta);

/* Translate a key press into pty input. @key is the event's key symbol and
 * @state its modifier bits (`PtxModifierType`). Returns true if consumed (so
 * the caller should not also treat it as text input). */
bool handle_key(TerminalApp *app, uint32_t key, uint32_t state);

#endif /* PTX_INPUT_H */
