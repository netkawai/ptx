#ifndef PTX_WIN32_COMPAT_H
#define PTX_WIN32_COMPAT_H

#include <stddef.h>
#include <wchar.h>

/* UTF-8 <-> UTF-16 helpers (malloc'ed results; free with free()). */
char *ptx_win32_utf16_to_utf8(const wchar_t *w);
wchar_t *ptx_win32_utf8_to_utf16(const char *s);

/* Format a Win32 error code / HRESULT as a malloc'ed UTF-8 message. */
char *ptx_win32_format_error(unsigned long code);
char *ptx_win32_format_hresult(long hr);

/* malloc'ed value of a wide environment variable, or NULL. */
wchar_t *ptx_win32_getenv(const wchar_t *name);

#endif /* PTX_WIN32_COMPAT_H */
