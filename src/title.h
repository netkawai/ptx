#ifndef PTX_TITLE_H
#define PTX_TITLE_H

#include "app.h"

#include <stddef.h>

/* Extract the final path component (handles both '/' and '\'). */
void ptx_title_basename(const char *path, char *out, size_t out_size);

/* Whether path is a filesystem root ("/", "C:\", etc.). */
bool ptx_title_is_root_dir(const char *path);

/* If launched at a filesystem root (Finder/open on macOS gives "/"), move to
 * the user's home directory like Terminal.app. */
void ptx_title_normalize_cwd(void);

/* Format "folder - shell - colsxrows" into out. */
void ptx_title_format(const char *folder, const char *shell,
                      int cols, int rows, char *out, size_t out_size);

/* Capture the current folder and shell/executor name for the window title.
 * executor_override is used for serial sessions (the port file name). */
void terminal_title_init(TerminalApp *app, const char *executor_override);

/* Refresh the window title after the grid size changes. */
void terminal_title_update(TerminalApp *app);

#endif /* PTX_TITLE_H */
