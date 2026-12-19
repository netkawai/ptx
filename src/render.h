#ifndef PTX_RENDER_H
#define PTX_RENDER_H

#include "app.h"

#include <stdbool.h>

/* Draw the full frame: cells, scrollbar, cursor and context menu. */
void render_terminal_cells(TerminalApp *app);

/* Whether the cursor is in its "on" blink phase right now. The main loop's
 * blink timer uses this to decide when a redraw is needed. */
bool cursor_blink_on(void);

#endif /* PTX_RENDER_H */
