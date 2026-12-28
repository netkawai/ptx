#ifndef PTX_WIN32_PTY_H
#define PTX_WIN32_PTY_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ptx_pty.h"

/* Wrap an already-configured serial HANDLE in the platform session object.
 * Takes ownership of @handle on success; the caller must close it if this
 * returns NULL. */
PtxPty *ptx_pty_from_serial(HANDLE handle);

#endif /* PTX_WIN32_PTY_H */
