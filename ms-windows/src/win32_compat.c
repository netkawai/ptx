#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "win32_compat.h"
#include "ptx_platform.h"

/* ---- UTF-8 / UTF-16 ------------------------------------------------- */

char *ptx_win32_utf16_to_utf8(const wchar_t *w) {
    if (!w) return NULL;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *out = malloc((size_t)n);
    if (!out) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL) <= 0) {
        free(out);
        return NULL;
    }
    return out;
}

wchar_t *ptx_win32_utf8_to_utf16(const char *s) {
    if (!s) return NULL;
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *out = malloc((size_t)n * sizeof(wchar_t));
    if (!out) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, out, n) <= 0) {
        free(out);
        return NULL;
    }
    return out;
}

/* ---- Errors --------------------------------------------------------- */

char *ptx_win32_format_error(unsigned long code) {
    wchar_t *msg = NULL;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                                 FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             NULL, (DWORD)code, 0, (LPWSTR)&msg, 0, NULL);
    if (!n || !msg)
        return ptx_platform_strdup("unknown Windows error");
    while (n > 0 && (msg[n - 1] == L'\r' || msg[n - 1] == L'\n' ||
                     msg[n - 1] == L' ' || msg[n - 1] == L'\t'))
        msg[--n] = L'\0';
    char *out = ptx_win32_utf16_to_utf8(msg);
    LocalFree(msg);
    return out ? out : ptx_platform_strdup("unknown Windows error");
}

char *ptx_win32_format_hresult(long hr) {
    unsigned long u = (unsigned long)hr;
    if ((u & 0xFFFF0000UL) == 0x80070000UL)
        return ptx_win32_format_error(u & 0xFFFFUL);
    return ptx_win32_format_error(u);
}

/* ---- Environment / paths -------------------------------------------- */

wchar_t *ptx_win32_getenv(const wchar_t *name) {
    DWORD n = GetEnvironmentVariableW(name, NULL, 0);
    if (n == 0) return NULL;
    wchar_t *buf = malloc((size_t)n * sizeof(wchar_t));
    if (!buf) return NULL;
    DWORD got = GetEnvironmentVariableW(name, buf, n);
    if (got == 0 || got >= n) {
        free(buf);
        return NULL;
    }
    return buf;
}

char *ptx_platform_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *out = malloc(n);
    if (out) memcpy(out, s, n);
    return out;
}

char *ptx_platform_strndup(const char *s, size_t n) {
    if (!s) return NULL;
    size_t len = 0;
    while (len < n && s[len]) len++;
    char *out = malloc(len + 1);
    if (!out) return NULL;
    memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

char *ptx_platform_getenv(const char *name) {
    wchar_t *wname = ptx_win32_utf8_to_utf16(name);
    if (!wname) return NULL;
    wchar_t *value = ptx_win32_getenv(wname);
    free(wname);
    if (!value) return NULL;
    char *out = ptx_win32_utf16_to_utf8(value);
    free(value);
    return out;
}

FILE *ptx_fopen_utf8(const char *path, const char *mode) {
    wchar_t *wpath = ptx_win32_utf8_to_utf16(path);
    wchar_t *wmode = ptx_win32_utf8_to_utf16(mode);
    if (!wpath || !wmode) {
        free(wpath);
        free(wmode);
        return NULL;
    }
    FILE *fp = _wfopen(wpath, wmode);
    free(wpath);
    free(wmode);
    return fp;
}

static char *env_utf8(const wchar_t *name) {
    wchar_t *value = ptx_win32_getenv(name);
    if (!value) return NULL;
    char *result = ptx_win32_utf16_to_utf8(value);
    free(value);
    return result;
}

char *ptx_platform_config_dir(void) {
    char *base = env_utf8(L"APPDATA");
    if (!base) return NULL;
    size_t n = strlen(base) + 6;              /* "\ptx" + NUL */
    char *out = malloc(n);
    if (out) snprintf(out, n, "%s\\ptx", base);
    free(base);
    return out;
}

char *ptx_platform_system_config_path(void) {
    char *base = env_utf8(L"ProgramData");
    if (!base) return NULL;
    size_t n = strlen(base) + 13;             /* "\ptx\config" + NUL */
    char *out = malloc(n);
    if (out) snprintf(out, n, "%s\\ptx\\config", base);
    free(base);
    return out;
}

char *ptx_platform_expand_home(const char *path) {
    if (!path || path[0] != '~') return ptx_platform_strdup(path);
    wchar_t *home_w = ptx_win32_getenv(L"USERPROFILE");
    if (!home_w) return ptx_platform_strdup(path + 1);
    char *home = ptx_win32_utf16_to_utf8(home_w);
    free(home_w);
    if (!home) return ptx_platform_strdup(path + 1);
    size_t len = strlen(home) + strlen(path + 1) + 1;
    char *out = malloc(len);
    if (out) snprintf(out, len, "%s%s", home, path + 1);
    free(home);
    return out;
}

char *ptx_platform_getcwd(void) {
    DWORD n = GetCurrentDirectoryW(0, NULL);
    if (n == 0) return NULL;
    wchar_t *buf = malloc((size_t)n * sizeof(wchar_t));
    if (!buf) return NULL;
    DWORD got = GetCurrentDirectoryW(n, buf);
    if (got == 0 || got >= n) {
        free(buf);
        return NULL;
    }
    char *out = ptx_win32_utf16_to_utf8(buf);
    free(buf);
    return out;
}

char *ptx_platform_home_dir(void) {
    char *home = env_utf8(L"USERPROFILE");
    if (home && *home) return home;
    free(home);
    wchar_t *drive = ptx_win32_getenv(L"HOMEDRIVE");
    wchar_t *path = ptx_win32_getenv(L"HOMEPATH");
    if (!drive || !path) {
        free(drive);
        free(path);
        return NULL;
    }
    size_t len = wcslen(drive) + wcslen(path) + 1;
    wchar_t *full = malloc(len * sizeof(wchar_t));
    char *out = NULL;
    if (full) {
        swprintf(full, len, L"%ls%ls", drive, path);
        out = ptx_win32_utf16_to_utf8(full);
        free(full);
    }
    free(drive);
    free(path);
    return out;
}

bool ptx_platform_chdir(const char *path) {
    if (!path || !*path) return false;
    wchar_t *wpath = ptx_win32_utf8_to_utf16(path);
    if (!wpath) return false;
    BOOL ok = SetCurrentDirectoryW(wpath);
    free(wpath);
    return ok != 0;
}

char *ptx_platform_shell_name(void) {
    char *path = env_utf8(L"PTX_SHELL");
    if (!path || !*path) {
        free(path);
        return ptx_platform_strdup("powershell");
    }
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    char *name = ptx_platform_strdup(*base ? base : path);
    free(path);
    if (!name) return NULL;
    size_t len = strlen(name);
    if (len > 4 && _stricmp(name + len - 4, ".exe") == 0)
        name[len - 4] = '\0';
    return name;
}

bool ptx_platform_font_candidate(int index, char *out, size_t out_size) {
    static const wchar_t *const names[] = {
        L"CascadiaMono.ttf",
        L"consola.ttf",
        L"cour.ttf",
    };
    if (!out || out_size == 0 || index < 0 ||
        index >= (int)(sizeof(names) / sizeof(names[0])))
        return false;

    wchar_t windir[MAX_PATH];
    UINT n = GetWindowsDirectoryW(windir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;

    wchar_t full[MAX_PATH + 64];
    if (swprintf(full, sizeof(full) / sizeof(full[0]),
                 L"%s\\Fonts\\%s", windir, names[index]) < 0)
        return false;

    char *utf8 = ptx_win32_utf16_to_utf8(full);
    if (!utf8) return false;
    snprintf(out, out_size, "%s", utf8);
    free(utf8);
    return true;
}
