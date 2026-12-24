#include "serial.h"
#include "ptx_error.h"

#include <stddef.h>

/* Serial is not implemented on Windows yet. Keep the shared config parser and
 * CLI compiling, and fail clearly when a serial session is requested. */

bool ptx_serial_configure(int fd, const PtxSerialConfig *cfg,
                          PtxError **error) {
    (void)fd;
    (void)cfg;
    if (error && !*error)
        *error = ptx_error_new(PTX_ERROR_DOMAIN_IO,
                               "serial ports are not supported on Windows yet");
    return false;
}

bool ptx_serial_read_config(int fd, PtxSerialConfig *out) {
    (void)fd;
    (void)out;
    return false;
}

bool serial_attach(TerminalApp *app, const char *path,
                   const PtxSerialConfig *cfg, PtxError **error) {
    (void)app;
    (void)path;
    (void)cfg;
    if (error && !*error)
        *error = ptx_error_new(PTX_ERROR_DOMAIN_IO,
                               "serial ports are not supported on Windows yet");
    return false;
}

const char *serial_describe(void) {
    return NULL;
}

void serial_cleanup(void) {
}
