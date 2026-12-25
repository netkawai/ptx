/*
 * Window title formatting tests: "folder - shell - colsxrows".
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "ptx_platform.h"
#include "title.h"

int main(void) {
    char buf[64];

    ptx_title_basename("/home/user/project", buf, sizeof(buf));
    assert(strcmp(buf, "project") == 0);
    ptx_title_basename("/home/user/project/", buf, sizeof(buf));
    assert(strcmp(buf, "project") == 0);
    ptx_title_basename("C:\\Users\\user\\project", buf, sizeof(buf));
    assert(strcmp(buf, "project") == 0);
    ptx_title_basename("/", buf, sizeof(buf));
    assert(strcmp(buf, "/") == 0);
    ptx_title_basename("", buf, sizeof(buf));
    assert(buf[0] == '\0');

    ptx_title_format("project", "zsh", 80, 24, buf, sizeof(buf));
    assert(strcmp(buf, "project - zsh - 80x24") == 0);
    ptx_title_format("", "", 120, 40, buf, sizeof(buf));
    assert(strcmp(buf, "? - ? - 120x40") == 0);

    assert(ptx_title_is_root_dir("/"));
    assert(ptx_title_is_root_dir("//"));
    assert(ptx_title_is_root_dir("C:\\"));
    assert(ptx_title_is_root_dir("C:/"));
    assert(ptx_title_is_root_dir("C:"));
    assert(!ptx_title_is_root_dir("/home/user"));
    assert(!ptx_title_is_root_dir("C:\\Users\\user"));

#ifndef _WIN32
    /* Launched at "/" (e.g. Finder/open) must move to the home directory. */
    char *old_cwd = ptx_platform_getcwd();
    char *home = ptx_platform_home_dir();
    assert(old_cwd && home && home[0]);
    assert(ptx_platform_chdir("/"));
    ptx_title_normalize_cwd();
    char *new_cwd = ptx_platform_getcwd();
    assert(new_cwd && !ptx_title_is_root_dir(new_cwd));
    assert(strcmp(new_cwd, home) == 0);
    assert(ptx_platform_chdir(old_cwd));
    free(new_cwd);
    free(home);
    free(old_cwd);
#endif

    TerminalApp app = { 0 };
    snprintf(app.folder_name, sizeof(app.folder_name), "project");
    snprintf(app.shell_name, sizeof(app.shell_name), "zsh");
    app.cols = 80;
    app.rows = 24;
    terminal_title_update(&app);
    assert(strcmp(app.title, "project - zsh - 80x24") == 0);

    app.cols = 132;
    app.rows = 43;
    terminal_title_update(&app);
    assert(strcmp(app.title, "project - zsh - 132x43") == 0);

    /* Serial mode: folder is "serial", executor is the port file name. */
    TerminalApp serial = { 0 };
    serial.cols = 80;
    serial.rows = 24;
    terminal_title_init(&serial, "/dev/ttyUSB0");
    assert(strcmp(serial.folder_name, "serial") == 0);
    assert(strcmp(serial.shell_name, "ttyUSB0") == 0);
    terminal_title_update(&serial);
    assert(strcmp(serial.title, "serial - ttyUSB0 - 80x24") == 0);

    puts("test_title: all ok");
    return 0;
}
