#ifndef PTX_CONFIG_H
#define PTX_CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#include "app.h"
#include "ptx.h"

/*
 * ptx configuration, read from a git-config-format file.
 *
 *     # ~/.config/ptx/config
 *     [ptx]
 *         scrollback = 20000
 *         paste-newline = crlf
 *
 *     [serial "ttyUSB0"]
 *         baud = 115200
 *         parity = even
 *
 * The file uses the same grammar as git's own configuration (see git-config(1)
 * section "CONFIGURATION FILE"): sections `[name]` and `[name "sub"]`,
 * `key = value` lines, `#` and `;` comments, quoted strings with `\n \t \" \\`
 * escapes, and booleans (`true/false yes/no on/off 1/0`, bare key = true).
 * Because the parser is generic, ptx could later share `.gitconfig`-style
 * fragments with other tools.
 *
 * Lookup order for the file itself:
 *   1. --config PATH            (applies to every key)
 *   2. $PTX_CONFIG
 *   3. $XDG_CONFIG_HOME/ptx/config, default ~/.config/ptx/config
 *   4. /etc/ptx/config          (system-wide, lowest priority)
 * Keys from a more specific file win; later lines win inside a file.
 */

/* ---- Generic git-config parser ----------------------------------- */

typedef struct PtxConfigEntry PtxConfigEntry;

/* Parse a config file into a list of "section.subsection.key -> value"
 * entries. @error receives a diagnostic with the offending line number on a
 * syntax error; a missing file is not an error (returns NULL without one). */
PtxConfigEntry *ptx_config_parse_file(const char *path, PtxError **error);
PtxConfigEntry *ptx_config_parse_string(const char *text, PtxError **error);

/* Full name with dots between the parts, e.g. "serial.ttyUSB0.baud". */
const char *ptx_config_entry_name(const PtxConfigEntry *entry);

/* Next entry in file order, or NULL at the end. */
const PtxConfigEntry *ptx_config_entry_next(const PtxConfigEntry *entry);

/* The entry's value; "" for a bare boolean key, NULL if no value was given. */
const char *ptx_config_entry_value(const PtxConfigEntry *entry);

/* First entry whose name matches case-insensitively, treating '-' and '_' as
 * equal (git's key normalisation), or NULL. */
const PtxConfigEntry *ptx_config_find(const PtxConfigEntry *entries,
                                      const char *name);

void ptx_config_free(PtxConfigEntry *entries);

/* ---- Typed ptx settings ------------------------------------------- */

typedef struct {
    /* [ptx] */
    int             scrollback;       /* history lines, clamped 0..1e6 */
    int             cols;
    int             rows;
    PtxPasteMode    paste_newline;
    /* [serial] */
    const char     *serial_path;      /* last [serial] value, optional */
    int             baud;
    int             data_bits;
    int             stop_bits;
    int             parity;           /* 0, 'e', 'o' */
    bool            hardware_flow;    /* [serial] hardware-flow */
} PtxConfig;

/* Resolve the effective config from all sources into @out (which need not be
 * initialised). @cli_path, when non-NULL, replaces file discovery entirely.
 * Unknown keys are ignored silently, like git does for values it does not
 * understand. Release heap fields with ptx_config_free_values(). */
void ptx_config_load(PtxConfig *out, const char *cli_path, PtxError **error);

/* The path that was read, or NULL if no file existed. */
const char *ptx_config_path(void);

void ptx_config_finish(void);

/* Release heap strings owned by a loaded PtxConfig (serial_path). */
void ptx_config_free_values(PtxConfig *cfg);

#endif /* PTX_CONFIG_H */
