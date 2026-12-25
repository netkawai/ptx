#ifndef PTX_PLATFORM_H
#define PTX_PLATFORM_H

/*
 * Small platform boundary used by otherwise-portable code:
 * UTF-8 file paths, environment/config locations, and font discovery.
 *
 * POSIX: src/platform_posix.c
 * Windows: ms-windows/src/win32_compat.c
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

char *ptx_platform_strdup(const char *s);
char *ptx_platform_strndup(const char *s, size_t n);

/* Returns a malloc'ed UTF-8 copy of the environment variable, or NULL. */
char *ptx_platform_getenv(const char *name);

/* fopen() with a UTF-8 path (uses _wfopen on Windows). */
FILE *ptx_fopen_utf8(const char *path, const char *mode);

/* User config directory (e.g. ~/.config/ptx or %APPDATA%\ptx), or NULL. */
char *ptx_platform_config_dir(void);

/* System-wide config file path (e.g. /etc/ptx/config or
 * %ProgramData%\ptx\config), or NULL. */
char *ptx_platform_system_config_path(void);

/* Expand a leading '~' using the home directory. Returns a new string. */
char *ptx_platform_expand_home(const char *path);

/* Current working directory as a malloc'ed UTF-8 path, or NULL. */
char *ptx_platform_getcwd(void);

/* User's home directory as a malloc'ed UTF-8 path, or NULL. */
char *ptx_platform_home_dir(void);

/* Change the process working directory. */
bool ptx_platform_chdir(const char *path);

/* Shell/executor file name (no directory), malloc'ed UTF-8, or NULL. */
char *ptx_platform_shell_name(void);

/* Enumerate monospace font candidates. Returns false when exhausted. */
bool ptx_platform_font_candidate(int index, char *out, size_t out_size);

#endif /* PTX_PLATFORM_H */
