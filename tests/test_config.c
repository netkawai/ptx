/*
 * Tests for the git-config-format reader (config.c).
 *
 * The grammar follows git-config(1) "CONFIGURATION FILE":
 *   - [section] / [section "sub"] headers, [section.sub] shorthand
 *   - key = value, bare key (boolean), case/-/_ insensitive keys
 *   - '#' and ';' comments, quoted values with \n \t \" \\ escapes
 *   - later entries win, unknown keys are ignored
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "config.h"

static void test_grammar(void) {
    static const char text[] =
        "# a comment\n"
        "; another comment\n"
        "[ptx]\n"
        "    scrollback = 20000\n"
        "    cols = 100\n"
        "    PASTE-Newline = as-is\n"      /* case + '-' normalise */
        "    name = \"quoted \\\"value\\\" here\"\n"
        "    bare-key\n"
        "[serial \"tty USB0\"]\n"
        "    baud = 230400\n"
        "    parity = odd\n"
        "[serial.ttyUSB1]\n"
        "    baud = 9600\n"
        "[serial]\n"
        "    flow-control = hardware\n";

    PtxError *error = NULL;
    PtxConfigEntry *entries = ptx_config_parse_string(text, &error);
    assert(entries != NULL);
    assert(error == NULL);

    const PtxConfigEntry *e;
    assert((e = ptx_config_find(entries, "ptx.scrollback")) && ptx_config_entry_value(e) &&
           strcmp(ptx_config_entry_value(e), "20000") == 0);
    assert((e = ptx_config_find(entries, "ptx.cols")) && ptx_config_entry_value(e) &&
           strcmp(ptx_config_entry_value(e), "100") == 0);
    /* '-' and '_' are the same, and the name is case-insensitive. */
    assert((e = ptx_config_find(entries, "ptx.paste_newline")) && ptx_config_entry_value(e));
    assert(strcmp(ptx_config_entry_value(e), "as-is") == 0);
    assert((e = ptx_config_find(entries, "serial.flow_control")) &&
           ptx_config_entry_value(e));
    assert(strcmp(ptx_config_entry_value(e), "hardware") == 0);

    /* Quoted value keeps inner quotes and drops the escapes. */
    assert((e = ptx_config_find(entries, "ptx.name")) && ptx_config_entry_value(e));
    assert(strcmp(ptx_config_entry_value(e), "quoted \"value\" here") == 0);

    /* Bare key has a NULL value (git: boolean true). */
    e = ptx_config_find(entries, "ptx.bare_key");
    assert(e != NULL && ptx_config_entry_value(e) == NULL);

    /* Subsection names, including one with a space. */
    assert((e = ptx_config_find(entries, "serial.tty USB0.baud")) && ptx_config_entry_value(e));
    assert(strcmp(ptx_config_entry_value(e), "230400") == 0);
    assert((e = ptx_config_find(entries, "serial.ttyUSB1.baud")) && ptx_config_entry_value(e));
    assert(strcmp(ptx_config_entry_value(e), "9600") == 0);

    /* Entry names are canonicalised to lower case. */
    assert(strcmp(ptx_config_entry_name(entries), "ptx.scrollback") == 0);

    ptx_config_free(entries);
    printf("  grammar: ok\n");
}

static void test_syntax_error(void) {
    PtxError *error = NULL;
    PtxConfigEntry *entries = ptx_config_parse_string(
        "[ptx]\n"
        "  value = \"unterminated\n", &error);
    assert(entries == NULL);
    assert(error != NULL);
    assert(strstr(ptx_error_get_message(error), ":2:") != NULL);
    ptx_error_free(error);
    printf("  syntax error reports a line: ok\n");
}

static void test_missing_file_is_empty(void) {
    PtxError *error = NULL;
    PtxConfigEntry *entries =
        ptx_config_parse_file("/nonexistent/ptx.conf", &error);
    assert(entries == NULL);
    assert(error == NULL);            /* absence is not an error */
    printf("  missing file: ok\n");
}

static void test_typed_values(const char *path) {
    PtxConfig cfg;
    PtxError *error = NULL;
    ptx_config_load(&cfg, path, &error);
    assert(error == NULL);

    assert(cfg.scrollback == 12345);
    assert(cfg.cols == 132);
    assert(cfg.paste_newline == PTX_PASTE_AS_IS);
    assert(cfg.baud == 57600);
    assert(cfg.parity == 'e');
    assert(cfg.data_bits == 7);
    assert(cfg.stop_bits == 2);
    assert(cfg.serial_path && strcmp(cfg.serial_path, "/dev/ttyS1") == 0);
    assert(cfg.hardware_flow == true);

    assert(strcmp(ptx_config_path(), path) == 0);
    ptx_config_free_values(&cfg);
    ptx_config_finish();
    printf("  typed values: ok\n");
}

static void test_defaults(void) {
    PtxConfig cfg;
    ptx_config_load(&cfg, "/nonexistent/ptx.conf", NULL);
    assert(cfg.paste_newline == PTX_PASTE_CR);
    assert(cfg.baud == 115200);
    assert(cfg.data_bits == 8);
    assert(cfg.stop_bits == 1);
    assert(cfg.serial_path == NULL);
    ptx_config_free_values(&cfg);
    ptx_config_finish();
    printf("  defaults: ok\n");
}

int main(int argc, char *argv[]) {
    printf("test_config\n");
    test_grammar();
    test_syntax_error();
    test_missing_file_is_empty();
    if (argc > 1) test_typed_values(argv[1]);
    test_defaults();
    printf("all config tests passed\n");
    return 0;
}
