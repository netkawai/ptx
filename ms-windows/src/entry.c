#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <fcntl.h>
#include <io.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "win32_compat.h"

int ptx_main(int argc, char **argv);

/* Wire a CRT stream to an inherited redirected handle (file/pipe), or fall
 * back to the attached console. A GUI-subsystem process starts with its CRT
 * streams unconnected even when cmd.exe/PowerShell passed a redirected
 * standard handle, so the redirected handle must be bound explicitly. */
static void wire_standard_stream(FILE *stream, DWORD which,
                                 const char *console_name,
                                 const char *mode, int flags) {
    int fd = _fileno(stream);
    intptr_t existing = (fd >= 0) ? _get_osfhandle(fd) : -1;
    if (existing != -1 && existing != -2) return;   /* already connected */

    HANDLE h = GetStdHandle(which);
    if (h != NULL && h != INVALID_HANDLE_VALUE) {
        DWORD type = GetFileType(h);
        if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE) {
            int newfd = _open_osfhandle((intptr_t)h, flags);
            if (newfd >= 0) {
                _dup2(newfd, fd);
                _close(newfd);
                return;
            }
        }
    }

    FILE *dummy = NULL;
    (void)freopen_s(&dummy, console_name, mode, stream);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous,
                    PWSTR command_line, int show_cmd) {
    (void)instance;
    (void)previous;
    (void)command_line;
    (void)show_cmd;

    /* GUI-subsystem process: attach to the parent console when launched from
     * cmd.exe or PowerShell so CLI output and warnings remain visible. Keep
     * redirected handles (ptx --help > file) intact. */
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        wire_standard_stream(stdout, STD_OUTPUT_HANDLE, "CONOUT$", "w", _O_TEXT);
        wire_standard_stream(stderr, STD_ERROR_HANDLE, "CONOUT$", "w", _O_TEXT);
        wire_standard_stream(stdin, STD_INPUT_HANDLE, "CONIN$", "r", _O_TEXT);
    }

    int argc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!wargv) return 1;

    char **argv = calloc((size_t)argc + 1, sizeof(char *));
    if (!argv) {
        LocalFree(wargv);
        return 1;
    }
    for (int i = 0; i < argc; i++) {
        argv[i] = ptx_win32_utf16_to_utf8(wargv[i]);
        if (!argv[i]) {
            for (int j = 0; j < i; j++) free(argv[j]);
            free(argv);
            LocalFree(wargv);
            return 1;
        }
    }

    int rc = ptx_main(argc, argv);

    for (int i = 0; i < argc; i++) free(argv[i]);
    free(argv);
    LocalFree(wargv);
    return rc;
}
