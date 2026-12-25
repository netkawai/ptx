#ifndef PTX_LAYOUT_H
#define PTX_LAYOUT_H

#include "app.h"

/* Create the viewport widgets (the vertical scrollbar). Call after the
 * adjustment exists. */
void layout_init(TerminalApp *app);

/* Destroy widgets created by layout_init(). */
void layout_free(TerminalApp *app);

/* Resize the window so it starts at cols x rows cells, unless that would be
 * larger than the display's usable area. Call after the font metrics exist. */
void layout_apply_initial_size(TerminalApp *app, int cols, int rows);

/* Recompute the grid size for a window of w x h pixels, resize libvterm,
 * notify the child via TIOCSWINSZ, and re-allocate the scrollbar. */
void recompute_layout(TerminalApp *app, int w, int h);

#endif /* PTX_LAYOUT_H */
