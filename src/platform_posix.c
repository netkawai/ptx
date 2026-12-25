#include "ptx_platform.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
    const char *value = getenv(name);
    return value ? ptx_platform_strdup(value) : NULL;
}

FILE *ptx_fopen_utf8(const char *path, const char *mode) {
    return fopen(path, mode);
}

char *ptx_platform_config_dir(void) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char *out = NULL;

    if (xdg && *xdg) {
        size_t n = strlen(xdg) + 5;          /* "/ptx" + NUL */
        out = malloc(n);
        if (out) snprintf(out, n, "%s/ptx", xdg);
        return out;
    }
    if (home && *home) {
        size_t n = strlen(home) + 13;        /* "/.config/ptx" + NUL */
        out = malloc(n);
        if (out) snprintf(out, n, "%s/.config/ptx", home);
        return out;
    }
    return NULL;
}

char *ptx_platform_system_config_path(void) {
    return ptx_platform_strdup("/etc/ptx/config");
}

char *ptx_platform_expand_home(const char *path) {
    if (!path || path[0] != '~') return ptx_platform_strdup(path);
    const char *home = getenv("HOME");
    if (!home) return ptx_platform_strdup(path + 1);
    size_t len = strlen(home) + strlen(path + 1) + 1;
    char *out = malloc(len);
    if (!out) return NULL;
    snprintf(out, len, "%s%s", home, path + 1);
    return out;
}

char *ptx_platform_getcwd(void) {
    size_t cap = 256;
    for (;;) {
        char *buf = malloc(cap);
        if (!buf) return NULL;
        if (getcwd(buf, cap)) return buf;
        free(buf);
        if (errno != ERANGE || cap >= (1u << 20)) return NULL;
        cap *= 2;
    }
}

char *ptx_platform_home_dir(void) {
    const char *home = getenv("HOME");
    if (!home || !*home) return NULL;
    return ptx_platform_strdup(home);
}

bool ptx_platform_chdir(const char *path) {
    if (!path || !*path) return false;
    return chdir(path) == 0;
}

static char *path_basename_dup(const char *path) {
    if (!path) return NULL;
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    return ptx_platform_strdup(*base ? base : path);
}

char *ptx_platform_shell_name(void) {
    const char *env_shell = getenv("SHELL");
    const char *shell = NULL;
    if (env_shell && env_shell[0] == '/' && access(env_shell, X_OK) == 0)
        shell = env_shell;
    if (!shell) {
        static const char *const fallbacks[] = {
            "/bin/zsh", "/usr/bin/zsh",
            "/bin/bash", "/usr/bin/bash",
            "/bin/sh", NULL
        };
        for (int i = 0; fallbacks[i]; i++) {
            if (access(fallbacks[i], X_OK) == 0) {
                shell = fallbacks[i];
                break;
            }
        }
    }
    if (!shell) return ptx_platform_strdup("sh");
    return path_basename_dup(shell);
}

bool ptx_platform_font_candidate(int index, char *out, size_t out_size) {
    static const char *const candidates[] = {
#if defined(__APPLE__)
        "/System/Library/Fonts/SFNSMono.ttf",   /* SF Mono Regular */
        "/System/Library/Fonts/Menlo.ttc",
        "/System/Library/Fonts/Monaco.ttf",
        "/System/Library/Fonts/Supplemental/Courier New.ttf",
#else
        /* Prefer faces with the full box-drawing and block set: TUIs like
         * opencode lean on U+2500..U+259F for their whole layout. */
        "/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
        "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
#endif
    };
    if (!out || out_size == 0 || index < 0 ||
        index >= (int)(sizeof(candidates) / sizeof(candidates[0])))
        return false;
    snprintf(out, out_size, "%s", candidates[index]);
    return true;
}
