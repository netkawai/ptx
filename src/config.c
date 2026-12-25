#include "config.h"
#include "ptx_platform.h"
#include "serial.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Entries                                                             */
/* ------------------------------------------------------------------ */

struct PtxConfigEntry {
    char *name;          /* "section.subsection.key", already normalised */
    char *value;         /* NULL when the key carried no value */
    PtxConfigEntry *next;
};

const char *ptx_config_entry_name(const PtxConfigEntry *entry) {
    return entry ? entry->name : NULL;
}

const char *ptx_config_entry_value(const PtxConfigEntry *entry) {
    return entry ? entry->value : NULL;
}

const PtxConfigEntry *ptx_config_entry_next(const PtxConfigEntry *entry) {
    return entry ? entry->next : NULL;
}

void ptx_config_free(PtxConfigEntry *entries) {
    while (entries) {
        PtxConfigEntry *next = entries->next;
        free(entries->name);
        free(entries->value);
        free(entries);
        entries = next;
    }
}

/* git's key normalisation: case-insensitive, '-' and '_' are the same. */
static bool name_eq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char ca = (char)tolower((unsigned char)*a);
        char cb = (char)tolower((unsigned char)*b);
        if (ca == '-') ca = '_';
        if (cb == '-') cb = '_';
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

const PtxConfigEntry *ptx_config_find(const PtxConfigEntry *entries,
                                      const char *name) {
    for (; entries; entries = entries->next)
        if (name_eq(entries->name, name)) return entries;
    return NULL;
}

/* ---- parsing ------------------------------------------------------ */

typedef struct {
    PtxConfigEntry *head, *tail;
} EntryList;

static void append_entry(EntryList *list, char *name, char *value) {
    PtxConfigEntry *entry = calloc(1, sizeof(*entry));
    if (!entry) { free(name); free(value); return; }
    entry->name = name;
    entry->value = value;
    if (list->tail) list->tail->next = entry;
    else list->head = entry;
    list->tail = entry;
}

static PtxError *syntax_error(const char *path, int line, const char *what) {
    char msg[512];
    snprintf(msg, sizeof(msg), "%s:%d: %s", path ? path : "<config>", line,
             what);
    return ptx_error_new(PTX_ERROR_DOMAIN_CORE, msg);
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
                       end[-1] == '\n'))
        end--;
    *end = '\0';
    return s;
}

/* Unquote and unescape a git-style value. With @allow_spaces the string may
 * contain unquoted words (section headers: "serial \"tty USB\""); otherwise
 * the value must be a single quoted or bare token. Returns a malloc'ed copy,
 * or NULL if the quoting is malformed. */
static char *parse_value(const char *raw, bool allow_spaces,
                         char **unquoted_tail) {
    char *out = malloc(strlen(raw) + 1);
    if (!out) return NULL;
    size_t n = 0;
    const char *p = raw;

    if (unquoted_tail) *unquoted_tail = NULL;

    while (*p) {
        if (*p == ' ' || *p == '\t') {
            if (!allow_spaces) p++;
            else break;
            continue;
        }
        if (*p == '"') {
            p++;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1]) {
                    p++;
                    switch (*p) {
                    case 'n': out[n++] = '\n'; break;
                    case 't': out[n++] = '\t'; break;
                    case 'b': out[n++] = '\b'; break;
                    case '\\': out[n++] = '\\'; break;
                    case '"': out[n++] = '"'; break;
                    default: return NULL;   /* git rejects unknown escapes */
                    }
                    p++;
                } else {
                    out[n++] = *p++;
                }
            }
            if (*p != '"') { free(out); return NULL; }
            p++;
            continue;
        }
        if (*p == '#') break;                   /* trailing comment */
        out[n++] = *p++;
    }
    out[n] = '\0';
    if (unquoted_tail) *unquoted_tail = (char *)(uintptr_t)p;
    return out;
}

/* Parse one line. @section and @subsection are the current state, updated in
 * place when a header is seen. Returns false on a syntax error. */
static bool parse_line(const char *line_text, int lineno,
                       char **section, char **subsection, EntryList *list,
                       PtxError **error, const char *path) {
    char *line = ptx_platform_strdup(line_text);
    if (!line) return true;
    /* Strip a UTF-8 BOM on the very first line. */
    char *cursor = line;
    if (lineno == 1 && (unsigned char)cursor[0] == 0xEF &&
        (unsigned char)cursor[1] == 0xBB && (unsigned char)cursor[2] == 0xBF)
        cursor += 3;
    cursor = trim(cursor);

    if (*cursor == '\0' || *cursor == '#' || *cursor == ';') {
        free(line);
        return true;
    }

    if (*cursor == '[') {
        char *close = strrchr(cursor, ']');
        if (!close) {
            /* git also accepts an unterminated section header at EOF; we keep
             * it simple and require the bracket. */
            if (error && !*error)
                *error = syntax_error(path, lineno, "unterminated section header");
            free(line);
            return false;
        }
        char *inner = trim(cursor + 1);
        *close = '\0';

        /* [name], [name "sub"], or the [name.sub] shorthand. The name stops
         * at whitespace, '.' or '"'; the rest (if any) is the subsection. */
        char *p = inner;
        while (*p && *p != ' ' && *p != '\t' && *p != '.' && *p != '"') p++;
        char *rest = p;
        char *name = ptx_platform_strndup(inner, (size_t)(p - inner));
        if (!name || *name == '\0') {
            free(name);
            if (error && !*error)
                *error = syntax_error(path, lineno, "missing section name");
            free(line);
            return false;
        }

        char *subvalue = NULL;
        char *rest_trimmed = trim(rest);
        if (*rest_trimmed == '.') {
            char *sub = trim(rest_trimmed + 1);
            if (*sub) subvalue = ptx_platform_strdup(sub);
        } else if (*rest_trimmed == '"') {
            subvalue = parse_value(rest_trimmed, true, NULL);
            if (!subvalue) {
                if (error && !*error)
                    *error = syntax_error(path, lineno, "malformed subsection");
                free(name);
                free(line);
                return false;
            }
        }

        free(*subsection);
        *subsection = subvalue;
        free(*section);
        *section = name;
        free(line);
        return true;
    }

    /* key = value, or a bare key (= true). */
    char *eq = strchr(cursor, '=');
    char *key_end = eq ? eq : cursor + strlen(cursor);
    char *keystart = cursor;
    char *k = keystart;
    while (k < key_end && (isalnum((unsigned char)*k) || *k == '-' || *k == '_'))
        k++;
    if (k == keystart) {
        if (error && !*error)
            *error = syntax_error(path, lineno, "expected a key");
        free(line);
        return false;
    }
    char *key = ptx_platform_strndup(keystart, (size_t)(k - keystart));
    /* Skip whitespace, then the '=', then whitespace, to reach the value. */
    char *rem = trim(k);
    if (eq && *rem == '=') rem = trim(rem + 1);

    char *value = NULL;
    if (eq) {
        value = parse_value(rem, false, NULL);
        if (!value) {
            if (error && !*error)
                *error = syntax_error(path, lineno, "malformed value");
            free(key);
            free(line);
            return false;
        }
        if (*value == '\0') { free(value); value = ptx_platform_strdup(""); }
    }

    /* Build "section[.subsection].key", all lower-cased with '_' for '-'. */
    char namebuf[512];
    int written = snprintf(namebuf, sizeof(namebuf), "%s%s%s.%s",
                           *section ? *section : "",
                           (*section && *subsection) ? "." : "",
                           *subsection ? *subsection : "",
                           key ? key : "");
    if (written > 0 && (size_t)written < sizeof(namebuf)) {
        for (char *c = namebuf; *c; c++) {
            if (*c == '-') *c = '_';
            else *c = (char)tolower((unsigned char)*c);
        }
        append_entry(list, ptx_platform_strdup(namebuf), value);
    } else {
        free(value);
    }
    free(key);
    free(line);
    return true;
}

/* Portable getline() replacement: returns the line length, or -1 at EOF.
 * *buf is grown as needed and remains owned by the caller. */
static long read_line(FILE *fp, char **buf, size_t *cap) {
    size_t len = 0;
    int c;

    if (!*buf) {
        *cap = 256;
        *buf = malloc(*cap);
        if (!*buf) return -1;
    }
    while ((c = fgetc(fp)) != EOF) {
        if (len + 2 > *cap) {
            size_t ncap = *cap * 2;
            char *nb = realloc(*buf, ncap);
            if (!nb) return -1;
            *buf = nb;
            *cap = ncap;
        }
        (*buf)[len++] = (char)c;
        if (c == '\n') break;
    }
    if (c == EOF && len == 0) return -1;
    (*buf)[len] = '\0';
    return (long)len;
}

static PtxConfigEntry *parse_stream(FILE *fp, const char *display_path,
                                    PtxError **error) {
    EntryList list = { NULL, NULL };
    char *section = NULL, *subsection = NULL;
    char *scratch = NULL;
    size_t scratch_cap = 0;
    int lineno = 0;

    /* parse_line() works on its own copy, so one line buffer is enough. */
    while (read_line(fp, &scratch, &scratch_cap) >= 0) {
        lineno++;
        if (!parse_line(scratch, lineno, &section, &subsection, &list, error,
                        display_path)) {
            free(scratch);
            free(section);
            free(subsection);
            ptx_config_free(list.head);
            return NULL;
        }
    }
    free(scratch);
    free(section);
    free(subsection);
    return list.head;
}

PtxConfigEntry *ptx_config_parse_file(const char *path, PtxError **error) {
    FILE *fp = ptx_fopen_utf8(path, "r");
    if (!fp) return NULL;
    PtxConfigEntry *entries = parse_stream(fp, path, error);
    fclose(fp);
    return entries;
}

PtxConfigEntry *ptx_config_parse_string(const char *text, PtxError **error) {
    EntryList list = { NULL, NULL };
    char *section = NULL, *subsection = NULL;
    const char *p = text ? text : "";
    int lineno = 0;

    for (;;) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char *line = malloc(len + 1);
        if (!line) break;
        memcpy(line, p, len);
        line[len] = '\0';
        lineno++;
        bool ok = parse_line(line, lineno, &section, &subsection, &list,
                             error, "<string>");
        free(line);
        if (!ok) {
            free(section);
            free(subsection);
            ptx_config_free(list.head);
            return NULL;
        }
        if (!nl) break;
        p = nl + 1;
        if (*p == '\0') break;
    }
    free(section);
    free(subsection);
    return list.head;
}

/* ------------------------------------------------------------------ */
/* Typed settings                                                      */
/* ------------------------------------------------------------------ */

static char *g_config_path;

static void set_serial_path(PtxConfig *cfg, const char *value) {
    /* The entry strings are freed after applying, so keep our own copy. */
    char *copy = ptx_platform_strdup(value);
    if (!copy) return;
    free((void *)cfg->serial_path);
    cfg->serial_path = copy;
}

static void apply_entries(PtxConfig *cfg, const PtxConfigEntry *entries) {
    for (const PtxConfigEntry *e = entries; e; e = e->next) {
        const char *v = e->value;

        if (name_eq(e->name, "ptx.scrollback") && v) {
            int n = atoi(v);
            if (n >= 0) cfg->scrollback = n > 1000000 ? 1000000 : n;
        } else if (name_eq(e->name, "ptx.cols") && v) {
            int n = atoi(v);
            if (n > 0) cfg->cols = n;
        } else if (name_eq(e->name, "ptx.rows") && v) {
            int n = atoi(v);
            if (n > 0) cfg->rows = n;
        } else if (name_eq(e->name, "ptx.paste_newline") && v) {
            if (name_eq(v, "crlf") || name_eq(v, "cr")) cfg->paste_newline = PTX_PASTE_CR;
            else if (name_eq(v, "as_is") || name_eq(v, "asis") || name_eq(v, "raw"))
                cfg->paste_newline = PTX_PASTE_AS_IS;
            else if (name_eq(v, "lf")) cfg->paste_newline = PTX_PASTE_LF;
        } else if (name_eq(e->name, "serial.path") && v) {
            set_serial_path(cfg, v);
        } else if (name_eq(e->name, "serial.baud") && v) {
            int baud = (int)ptx_serial_baud_from_string(v);
            if (baud) cfg->baud = baud;
        } else if (name_eq(e->name, "serial.data_bits") && v) {
            int n = atoi(v);
            if (n >= 5 && n <= 8) cfg->data_bits = n;
        } else if (name_eq(e->name, "serial.stop_bits") && v) {
            int n = atoi(v);
            if (n == 1 || n == 2) cfg->stop_bits = n;
        } else if (name_eq(e->name, "serial.parity") && v) {
            if (name_eq(v, "none")) cfg->parity = 0;
            else if (name_eq(v, "even")) cfg->parity = 'e';
            else if (name_eq(v, "odd")) cfg->parity = 'o';
        } else if (name_eq(e->name, "serial.hardware_flow")) {
            /* Accept "hardware"/"software"/"none" or a git boolean. */
            if (name_eq(v, "hardware") || name_eq(v, "rtscts") || name_eq(v, "true"))
                cfg->hardware_flow = true;
            else if (name_eq(v, "software") || name_eq(v, "none") ||
                     name_eq(v, "false"))
                cfg->hardware_flow = false;
        }
        /* Unknown keys are ignored on purpose: git does the same, so a file
         * can carry settings for other tools. */
    }
}

static void load_file(PtxConfig *cfg, const char *path, PtxError **error) {
    PtxConfigEntry *entries = ptx_config_parse_file(path, error);
    if (!entries) return;
    apply_entries(cfg, entries);
    ptx_config_free(entries);
    if (!g_config_path) g_config_path = ptx_platform_strdup(path);
}

void ptx_config_load(PtxConfig *out, const char *cli_path, PtxError **error) {
    /* @out need not be initialised; release with ptx_config_free_values(). */
    memset(out, 0, sizeof(*out));
    out->paste_newline = PTX_PASTE_CR;
    out->scrollback = 5000;
    out->baud = 115200;
    out->data_bits = 8;
    out->stop_bits = 1;

    if (cli_path) {
        load_file(out, cli_path, error);
        return;
    }

    /* System-wide first, so user settings override it. */
    char *system_path = ptx_platform_system_config_path();
    if (system_path) {
        PtxConfigEntry *system = ptx_config_parse_file(system_path, NULL);
        if (system) {
            apply_entries(out, system);
            ptx_config_free(system);
            g_config_path = ptx_platform_strdup(system_path);
        }
        free(system_path);
    }

    char *env = ptx_platform_getenv("PTX_CONFIG");
    if (env && *env) {
        char *expanded = ptx_platform_expand_home(env);
        load_file(out, expanded, error);
        free(expanded);
        free(env);
        return;
    }
    free(env);

    char *config_dir = ptx_platform_config_dir();
    if (!config_dir) return;
    size_t path_len = strlen(config_dir) + 8;   /* "/config" + NUL */
    char *user_path = malloc(path_len);
    if (user_path) {
        snprintf(user_path, path_len, "%s/config", config_dir);
        load_file(out, user_path, error);
        free(user_path);
    }
    free(config_dir);
}

const char *ptx_config_path(void) {
    return g_config_path;
}

void ptx_config_finish(void) {
    free(g_config_path);
    g_config_path = NULL;
}

void ptx_config_free_values(PtxConfig *cfg) {
    if (!cfg) return;
    free((void *)cfg->serial_path);
    cfg->serial_path = NULL;
}
