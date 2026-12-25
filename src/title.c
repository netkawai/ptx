#include "title.h"
#include "ptx.h"
#include "ptx_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool title_separator(char c) {
    return c == '/' || c == '\\';
}

void ptx_title_basename(const char *path, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!path || !*path) return;

    size_t len = strlen(path);
    while (len > 1 && title_separator(path[len - 1])) len--;

    size_t start = 0;
    for (size_t i = len; i > 0; i--) {
        if (title_separator(path[i - 1])) {
            start = i;
            break;
        }
    }
    if (start >= len) start = 0;

    size_t n = len - start;
    if (n >= out_size) n = out_size - 1;
    memcpy(out, path + start, n);
    out[n] = '\0';
}

bool ptx_title_is_root_dir(const char *path) {
    if (!path || !*path) return false;

    bool all_separators = true;
    for (const char *p = path; *p; p++) {
        if (!title_separator(*p)) {
            all_separators = false;
            break;
        }
    }
    if (all_separators) return true;

    /* Windows drive root: "C:" or "C:\" / "C:/". */
    bool letter = (path[0] >= 'A' && path[0] <= 'Z') ||
                  (path[0] >= 'a' && path[0] <= 'z');
    if (letter && path[1] == ':') {
        if (path[2] == '\0') return true;
        if (title_separator(path[2]) && path[3] == '\0') return true;
    }
    return false;
}

void ptx_title_normalize_cwd(void) {
    char *cwd = ptx_platform_getcwd();
    if (cwd && ptx_title_is_root_dir(cwd)) {
        char *home = ptx_platform_home_dir();
        if (home && *home) ptx_platform_chdir(home);
        free(home);
    }
    free(cwd);
}

void ptx_title_format(const char *folder, const char *shell,
                      int cols, int rows, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    const char *f = (folder && *folder) ? folder : "?";
    const char *s = (shell && *shell) ? shell : "?";
    snprintf(out, out_size, "%s - %s - %dx%d", f, s, cols, rows);
}

void terminal_title_init(TerminalApp *app, const char *executor_override) {
    if (!app) return;

    if (executor_override && *executor_override) {
        /* Serial session: the "folder" is the fixed "serial" label and the
         * executor is the selected port device file name. */
        snprintf(app->folder_name, sizeof(app->folder_name), "serial");
        ptx_title_basename(executor_override, app->shell_name,
                           sizeof(app->shell_name));
    } else {
        char *cwd = ptx_platform_getcwd();
        ptx_title_basename(cwd, app->folder_name, sizeof(app->folder_name));
        free(cwd);
        char *shell = ptx_platform_shell_name();
        ptx_title_basename(shell, app->shell_name, sizeof(app->shell_name));
        free(shell);
    }
    if (!app->folder_name[0])
        snprintf(app->folder_name, sizeof(app->folder_name), "?");
    if (!app->shell_name[0])
        snprintf(app->shell_name, sizeof(app->shell_name), "?");

    app->title[0] = '\0';
}

void terminal_title_update(TerminalApp *app) {
    if (!app) return;
    char title[sizeof(app->title)];
    ptx_title_format(app->folder_name, app->shell_name,
                     app->cols, app->rows, title, sizeof(title));
    if (strcmp(title, app->title) == 0) return;
    snprintf(app->title, sizeof(app->title), "%s", title);
    if (app->application)
        ptx_application_set_title(app->application, app->title);
}
