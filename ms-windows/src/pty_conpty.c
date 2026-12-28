#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "ptx.h"
#include "ptx_pty.h"
#include "ptx_platform.h"
#include "win32_compat.h"
#include "win32_pty.h"

#define PTX_CONPTY_QUEUE_CAP (1024u * 1024u)
#define PTX_READ_CHUNK 4096

struct PtxPty {
    HPCON hpc;
    HANDLE input_write;
    HANDLE output_read;
    HANDLE process;
    HANDLE writer_thread;
    bool is_serial;
    HANDLE serial_handle;

    CRITICAL_SECTION lock;
    CONDITION_VARIABLE cond;
    unsigned char *queue;
    size_t q_cap;
    size_t q_head;
    size_t q_len;

    bool closing;
    bool writer_stop;
    bool writer_dead;
    LONG eof;
    int last_rows;
    int last_cols;
    bool shutdown_done;
};

static void set_error_msg(PtxError **error, const char *msg) {
    if (error && !*error)
        *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, msg);
}

static void set_error_win32(PtxError **error, const char *what, DWORD code) {
    char *msg = ptx_win32_format_error((unsigned long)code);
    char buf[512];
    snprintf(buf, sizeof(buf), "%s: %s (error %lu)", what,
             msg ? msg : "unknown error", (unsigned long)code);
    free(msg);
    set_error_msg(error, buf);
}

static void set_error_hresult(PtxError **error, const char *what, HRESULT hr) {
    char *msg = ptx_win32_format_hresult((long)hr);
    char buf[512];
    snprintf(buf, sizeof(buf), "%s failed: %s (0x%08lx)", what,
             msg ? msg : "unknown error", (unsigned long)hr);
    free(msg);
    set_error_msg(error, buf);
}

/* ---- Shell resolution ----------------------------------------------- */

static bool file_exists_w(const wchar_t *path) {
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

/* Quote one argument using the CommandLineToArgvW-compatible rules. */
static wchar_t *quote_arg(const wchar_t *arg) {
    size_t n = wcslen(arg);
    wchar_t *out = malloc((n * 2 + 4) * sizeof(wchar_t));
    if (!out) return NULL;
    wchar_t *p = out;
    *p++ = L'"';
    size_t backslashes = 0;
    for (size_t i = 0; i < n; i++) {
        wchar_t c = arg[i];
        if (c == L'\\') {
            backslashes++;
            continue;
        }
        if (c == L'"') {
            for (size_t j = 0; j < backslashes * 2 + 1; j++)
                *p++ = L'\\';
            *p++ = L'"';
            backslashes = 0;
            continue;
        }
        while (backslashes > 0) {
            *p++ = L'\\';
            backslashes--;
        }
        *p++ = c;
    }
    for (size_t j = 0; j < backslashes * 2; j++)
        *p++ = L'\\';
    *p++ = L'"';
    *p = L'\0';
    return out;
}

static bool resolve_shell(wchar_t **out_path, wchar_t **out_cmdline,
                          PtxError **error) {
    wchar_t *path = ptx_win32_getenv(L"PTX_SHELL");
    if (path && path[0] == L'\0') {
        free(path);
        path = NULL;
    }

    if (!path) {
        wchar_t sys[MAX_PATH];
        UINT n = GetSystemDirectoryW(sys, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            set_error_win32(error, "GetSystemDirectoryW", GetLastError());
            return false;
        }
        static const wchar_t suffix[] =
            L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        size_t len = wcslen(sys) + wcslen(suffix) + 1;
        path = malloc(len * sizeof(wchar_t));
        if (!path) {
            set_error_msg(error, "Out of memory");
            return false;
        }
        swprintf(path, len, L"%s%s", sys, suffix);
    }

    if (!file_exists_w(path)) {
        char *utf8 = ptx_win32_utf16_to_utf8(path);
        char buf[1024];
        snprintf(buf, sizeof(buf), "Windows PowerShell not found at %s",
                 utf8 ? utf8 : "?");
        free(utf8);
        set_error_msg(error, buf);
        free(path);
        return false;
    }

    wchar_t *quoted = quote_arg(path);
    if (!quoted) {
        free(path);
        set_error_msg(error, "Out of memory");
        return false;
    }
    static const wchar_t args[] = L" -NoLogo";
    size_t clen = wcslen(quoted) + wcslen(args) + 1;
    wchar_t *cmdline = malloc(clen * sizeof(wchar_t));
    if (!cmdline) {
        free(quoted);
        free(path);
        set_error_msg(error, "Out of memory");
        return false;
    }
    swprintf(cmdline, clen, L"%s%s", quoted, args);
    free(quoted);

    *out_path = path;
    *out_cmdline = cmdline;
    return true;
}

/* ---- Environment block (parent environment + TERM) ------------------ */

static int env_cmp(const void *a, const void *b) {
    const wchar_t *sa = *(const wchar_t *const *)a;
    const wchar_t *sb = *(const wchar_t *const *)b;
    return _wcsicmp(sa, sb);
}

static wchar_t *build_env_block(void) {
    wchar_t *parent = GetEnvironmentStringsW();
    if (!parent) return NULL;

    size_t count = 0;
    for (const wchar_t *p = parent; *p; p += wcslen(p) + 1)
        count++;

    const wchar_t **items = malloc((count + 1) * sizeof(*items));
    if (!items) {
        FreeEnvironmentStringsW(parent);
        return NULL;
    }

    size_t n = 0;
    for (const wchar_t *p = parent; *p; p += wcslen(p) + 1) {
        if (_wcsnicmp(p, L"TERM=", 5) == 0) continue;
        items[n++] = p;
    }
    static const wchar_t term[] = L"TERM=xterm-256color";
    items[n++] = term;

    qsort(items, n, sizeof(*items), env_cmp);

    size_t total = 1;
    for (size_t i = 0; i < n; i++)
        total += wcslen(items[i]) + 1;

    wchar_t *block = LocalAlloc(LPTR, total * sizeof(wchar_t));
    if (block) {
        wchar_t *dst = block;
        for (size_t i = 0; i < n; i++) {
            size_t len = wcslen(items[i]) + 1;
            memcpy(dst, items[i], len * sizeof(wchar_t));
            dst += len;
        }
        *dst = L'\0';
    }

    free(items);
    FreeEnvironmentStringsW(parent);
    return block;
}

/* ---- Writer thread -------------------------------------------------- */

static DWORD WINAPI writer_proc(LPVOID arg) {
    PtxPty *pty = arg;
    unsigned char chunk[4096];

    for (;;) {
        EnterCriticalSection(&pty->lock);
        while (pty->q_len == 0 && !pty->writer_stop && !pty->closing &&
               !pty->writer_dead) {
            SleepConditionVariableCS(&pty->cond, &pty->lock, INFINITE);
        }
        if (pty->writer_stop || pty->closing || pty->writer_dead ||
            pty->input_write == INVALID_HANDLE_VALUE) {
            LeaveCriticalSection(&pty->lock);
            break;
        }

        size_t take = pty->q_len;
        if (take > sizeof(chunk)) take = sizeof(chunk);
        size_t first = pty->q_cap - pty->q_head;
        if (first > take) first = take;
        memcpy(chunk, pty->queue + pty->q_head, first);
        if (take > first)
            memcpy(chunk + first, pty->queue, take - first);
        pty->q_head = (pty->q_head + take) % pty->q_cap;
        pty->q_len -= take;
        LeaveCriticalSection(&pty->lock);

        size_t off = 0;
        while (off < take) {
            DWORD written = 0;
            if (!WriteFile(pty->input_write, chunk + off,
                           (DWORD)(take - off), &written, NULL) ||
                written == 0) {
                DWORD err = GetLastError();
                EnterCriticalSection(&pty->lock);
                pty->writer_dead = true;
                LeaveCriticalSection(&pty->lock);
                if (err != ERROR_BROKEN_PIPE && err != ERROR_NO_DATA &&
                    err != ERROR_OPERATION_ABORTED &&
                    err != ERROR_PIPE_NOT_CONNECTED) {
                    char *msg = ptx_win32_format_error((unsigned long)err);
                    ptx_warning("ConPTY input write failed: %s",
                                msg ? msg : "unknown error");
                    free(msg);
                }
                return 0;
            }
            off += written;
        }
    }
    return 0;
}

/* ---- Spawn ---------------------------------------------------------- */

PtxPty *ptx_pty_spawn(int rows, int cols, PtxError **error) {
    HANDLE input_read = NULL;
    HANDLE input_write = NULL;
    HANDLE output_read = NULL;
    HANDLE output_write = NULL;
    HPCON hpc = NULL;
    PPROC_THREAD_ATTRIBUTE_LIST attrs = NULL;
    bool attrs_ready = false;
    wchar_t *shell_path = NULL;
    wchar_t *cmdline = NULL;
    wchar_t *env_block = NULL;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    bool process_created = false;
    PtxPty *pty = NULL;

    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    if (rows > SHRT_MAX) rows = SHRT_MAX;
    if (cols > SHRT_MAX) cols = SHRT_MAX;

    if (!resolve_shell(&shell_path, &cmdline, error))
        goto cleanup;

    env_block = build_env_block();
    if (!env_block) {
        set_error_msg(error, "Out of memory building the environment");
        goto cleanup;
    }

    if (!CreatePipe(&input_read, &input_write, NULL, 0)) {
        set_error_win32(error, "CreatePipe(input)", GetLastError());
        goto cleanup;
    }
    if (!CreatePipe(&output_read, &output_write, NULL, 0)) {
        set_error_win32(error, "CreatePipe(output)", GetLastError());
        goto cleanup;
    }
    SetHandleInformation(input_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(output_read, HANDLE_FLAG_INHERIT, 0);

    COORD size;
    size.X = (SHORT)cols;
    size.Y = (SHORT)rows;
    HRESULT hr = CreatePseudoConsole(size, input_read, output_write, 0, &hpc);
    if (FAILED(hr)) {
        hpc = NULL;
        set_error_hresult(error, "CreatePseudoConsole", hr);
        goto cleanup;
    }

    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    attrs = HeapAlloc(GetProcessHeap(), 0, attr_size);
    if (!attrs) {
        set_error_msg(error, "Out of memory");
        goto cleanup;
    }
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size)) {
        set_error_win32(error, "InitializeProcThreadAttributeList",
                        GetLastError());
        goto cleanup;
    }
    attrs_ready = true;
    if (!UpdateProcThreadAttribute(attrs, 0,
                                   PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                   hpc, sizeof(hpc), NULL, NULL)) {
        set_error_win32(error, "UpdateProcThreadAttribute", GetLastError());
        goto cleanup;
    }

    STARTUPINFOEXW si;
    ZeroMemory(&si, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    /* Keep the child from inheriting the host's standard handles (which would
     * bypass the pseudoconsole when ptx itself is launched from a console or
     * has redirected stdout/stderr). With STARTF_USESTDHANDLES and null
     * handles, the child gets its handles from the pseudoconsole. */
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.lpAttributeList = attrs;

    if (!CreateProcessW(shell_path, cmdline, NULL, NULL, FALSE,
                        EXTENDED_STARTUPINFO_PRESENT |
                            CREATE_UNICODE_ENVIRONMENT,
                        env_block, NULL, &si.StartupInfo, &pi)) {
        set_error_win32(error, "CreateProcessW(Windows PowerShell)",
                        GetLastError());
        goto cleanup;
    }
    process_created = true;

    /* The child-side pipe ends are no longer needed by the host once
     * CreateProcessW() has attached the child to the pseudoconsole. */
    CloseHandle(input_read);
    input_read = NULL;
    CloseHandle(output_write);
    output_write = NULL;
    CloseHandle(pi.hThread);
    pi.hThread = NULL;

    DeleteProcThreadAttributeList(attrs);
    attrs_ready = false;
    HeapFree(GetProcessHeap(), 0, attrs);
    attrs = NULL;

    pty = calloc(1, sizeof(*pty));
    if (!pty) {
        set_error_msg(error, "Out of memory");
        goto cleanup;
    }
    InitializeCriticalSection(&pty->lock);
    InitializeConditionVariable(&pty->cond);
    pty->hpc = hpc;
    hpc = NULL;
    pty->input_write = input_write;
    input_write = NULL;
    pty->output_read = output_read;
    output_read = NULL;
    pty->process = pi.hProcess;
    pi.hProcess = NULL;
    pty->last_rows = rows;
    pty->last_cols = cols;
    pty->q_cap = PTX_CONPTY_QUEUE_CAP;
    pty->queue = malloc(pty->q_cap);
    if (!pty->queue) {
        set_error_msg(error, "Out of memory");
        ptx_pty_shutdown(pty);
        ptx_pty_free(pty);
        pty = NULL;
        goto cleanup;
    }

    pty->writer_thread = CreateThread(NULL, 0, writer_proc, pty, 0, NULL);
    if (!pty->writer_thread) {
        set_error_win32(error, "CreateThread(writer)", GetLastError());
        ptx_pty_shutdown(pty);
        ptx_pty_free(pty);
        pty = NULL;
        goto cleanup;
    }

    free(shell_path);
    free(cmdline);
    LocalFree(env_block);
    return pty;

cleanup:
    if (process_created) {
        /* A live session with no PtxPty wrapper (only on OOM): close the
         * output pipe first so ClosePseudoConsole cannot block on an undrained
         * final frame, then close the session and terminate the child. */
        if (output_read) {
            CloseHandle(output_read);
            output_read = NULL;
        }
        if (hpc) {
            ClosePseudoConsole(hpc);
            hpc = NULL;
        }
        if (pi.hProcess) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
            CloseHandle(pi.hProcess);
            pi.hProcess = NULL;
        }
    } else {
        if (input_write) { CloseHandle(input_write); input_write = NULL; }
        if (output_read) { CloseHandle(output_read); output_read = NULL; }
        if (hpc) { ClosePseudoConsole(hpc); hpc = NULL; }
        if (pi.hProcess) { CloseHandle(pi.hProcess); pi.hProcess = NULL; }
    }
    if (pi.hThread) CloseHandle(pi.hThread);
    if (input_read) CloseHandle(input_read);
    if (output_write) CloseHandle(output_write);
    if (attrs) {
        if (attrs_ready) DeleteProcThreadAttributeList(attrs);
        HeapFree(GetProcessHeap(), 0, attrs);
    }
    if (env_block) LocalFree(env_block);
    free(shell_path);
    free(cmdline);
    return NULL;
}

PtxPty *ptx_pty_from_fd(int fd) {
    (void)fd;
    return NULL;
}

PtxPty *ptx_pty_from_serial(HANDLE serial_handle) {
    if (!serial_handle || serial_handle == INVALID_HANDLE_VALUE)
        return NULL;
    PtxPty *pty = calloc(1, sizeof(*pty));
    if (!pty) return NULL;
    InitializeCriticalSection(&pty->lock);
    InitializeConditionVariable(&pty->cond);
    pty->is_serial = true;
    pty->serial_handle = serial_handle;
    pty->eof = 0;
    return pty;
}

/* ---- Read / write / resize ------------------------------------------ */

PtxPtyReadResult ptx_pty_read(PtxPty *pty, size_t max,
                              void **bytes, PtxError **error) {
    if (bytes) *bytes = NULL;
    if (!pty) return PTX_PTY_READ_EOF;
    if (!pty->is_serial &&
        (pty->output_read == INVALID_HANDLE_VALUE ||
         pty->output_read == NULL))
        return PTX_PTY_READ_EOF;

    if (max == 0) max = 1;
    if (max > PTX_READ_CHUNK) max = PTX_READ_CHUNK;

    unsigned char buf[PTX_READ_CHUNK];
    DWORD n = 0;
    BOOL read_ok;
    if (pty->is_serial) {
        if (!pty->serial_handle ||
            InterlockedCompareExchange(&pty->eof, 0, 0) != 0)
            return PTX_PTY_READ_EOF;
        read_ok = ReadFile(pty->serial_handle, buf, (DWORD)max, &n, NULL);
    } else {
        read_ok = ReadFile(pty->output_read, buf, (DWORD)max, &n, NULL);
    }
    if (!read_ok) {
        DWORD err = GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED ||
            err == ERROR_NO_DATA || err == ERROR_OPERATION_ABORTED ||
            (pty->is_serial &&
             (err == ERROR_DEVICE_REMOVED ||
              err == ERROR_DEVICE_NOT_CONNECTED ||
              InterlockedCompareExchange(&pty->eof, 0, 0) != 0)))
            return PTX_PTY_READ_EOF;
        char *msg = ptx_win32_format_error((unsigned long)err);
        if (error && !*error) {
            char out[512];
            snprintf(out, sizeof(out), "ReadFile(%s): %s (error %lu)",
                     pty->is_serial ? "serial" : "ConPTY",
                     msg ? msg : "unknown error", (unsigned long)err);
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, out);
        }
        free(msg);
        return PTX_PTY_READ_ERROR;
    }
    /* Serial immediate-return mode reports "nothing yet" as 0 bytes; a
     * ConPTY pipe returning 0 means the shell side closed. */
    if (n == 0)
        return pty->is_serial ? PTX_PTY_READ_AGAIN : PTX_PTY_READ_EOF;

    void *chunk = ptx_bytes_new(buf, (size_t)n);
    if (!chunk) {
        if (error && !*error)
            *error = ptx_error_new(PTX_ERROR_DOMAIN_IO, "Out of memory");
        return PTX_PTY_READ_ERROR;
    }
    if (bytes) *bytes = chunk;
    return PTX_PTY_READ_DATA;
}

size_t ptx_pty_write(PtxPty *pty, const void *data, size_t len) {
    if (!pty || !data || len == 0) return 0;

    if (pty->is_serial) {
        if (!pty->serial_handle ||
            InterlockedCompareExchange(&pty->eof, 0, 0) != 0)
            return 0;
        const unsigned char *p = data;
        size_t done = 0;
        ULONGLONG start = GetTickCount64();
        while (done < len) {
            size_t remain = len - done;
            DWORD want = (DWORD)(remain > 0x10000u ? 0x10000u : remain);
            DWORD wrote = 0;
            if (!WriteFile(pty->serial_handle, p + done, want, &wrote, NULL)) {
                DWORD err = GetLastError();
                if (err != ERROR_OPERATION_ABORTED && err != ERROR_TIMEOUT) {
                    char *msg = ptx_win32_format_error((unsigned long)err);
                    ptx_warning("Serial write failed: %s",
                                msg ? msg : "unknown error");
                    free(msg);
                }
                break;
            }
            if (wrote == 0) {
                if (GetTickCount64() - start > 5000ULL) break;
                Sleep(1);
                continue;
            }
            done += wrote;
        }
        return done;
    }

    EnterCriticalSection(&pty->lock);
    if (pty->closing || pty->writer_stop || pty->writer_dead ||
        pty->input_write == INVALID_HANDLE_VALUE ||
        pty->input_write == NULL) {
        LeaveCriticalSection(&pty->lock);
        return 0;
    }

    size_t space = pty->q_cap - pty->q_len;
    if (len > space) len = space;
    if (len > 0) {
        size_t tail = (pty->q_head + pty->q_len) % pty->q_cap;
        size_t first = pty->q_cap - tail;
        if (first > len) first = len;
        memcpy(pty->queue + tail, data, first);
        if (len > first)
            memcpy(pty->queue, (const unsigned char *)data + first,
                   len - first);
        pty->q_len += len;
        WakeConditionVariable(&pty->cond);
    }
    LeaveCriticalSection(&pty->lock);
    return len;
}

bool ptx_pty_resize(PtxPty *pty, int rows, int cols,
                    int width_px, int height_px) {
    (void)width_px;
    (void)height_px;
    if (!pty || !pty->hpc) return false;

    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    if (rows > SHRT_MAX) rows = SHRT_MAX;
    if (cols > SHRT_MAX) cols = SHRT_MAX;

    if (rows == pty->last_rows && cols == pty->last_cols)
        return true;

    COORD size;
    size.X = (SHORT)cols;
    size.Y = (SHORT)rows;
    HRESULT hr = ResizePseudoConsole(pty->hpc, size);
    if (FAILED(hr)) {
        char *msg = ptx_win32_format_hresult((long)hr);
        ptx_warning("ResizePseudoConsole failed: %s (0x%08lx)",
                    msg ? msg : "unknown error", (unsigned long)hr);
        free(msg);
        return false;
    }
    pty->last_rows = rows;
    pty->last_cols = cols;
    return true;
}

/* ---- Shutdown / free ------------------------------------------------ */

void ptx_pty_shutdown(PtxPty *pty) {
    if (!pty || pty->shutdown_done) return;
    pty->shutdown_done = true;

    if (pty->is_serial) {
        EnterCriticalSection(&pty->lock);
        pty->closing = true;
        InterlockedExchange(&pty->eof, 1);
        LeaveCriticalSection(&pty->lock);
        if (pty->serial_handle)
            CancelIoEx(pty->serial_handle, NULL);
        return;
    }

    EnterCriticalSection(&pty->lock);
    pty->closing = true;
    pty->writer_stop = true;
    WakeAllConditionVariable(&pty->cond);
    LeaveCriticalSection(&pty->lock);

    if (pty->writer_thread)
        CancelSynchronousIo(pty->writer_thread);

    if (pty->hpc) {
        ClosePseudoConsole(pty->hpc);
        pty->hpc = NULL;
    }

    if (pty->writer_thread) {
        CancelSynchronousIo(pty->writer_thread);
        WaitForSingleObject(pty->writer_thread, INFINITE);
        CloseHandle(pty->writer_thread);
        pty->writer_thread = NULL;
    }

    if (pty->process) {
        if (WaitForSingleObject(pty->process, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(pty->process, 1);
            WaitForSingleObject(pty->process, 2000);
        }
        CloseHandle(pty->process);
        pty->process = NULL;
    }

    InterlockedExchange(&pty->eof, 1);
}

void ptx_pty_free(PtxPty *pty) {
    if (!pty) return;
    ptx_pty_shutdown(pty);

    if (pty->input_write) {
        CloseHandle(pty->input_write);
        pty->input_write = NULL;
    }
    if (pty->output_read) {
        CloseHandle(pty->output_read);
        pty->output_read = NULL;
    }
    if (pty->serial_handle) {
        CloseHandle(pty->serial_handle);
        pty->serial_handle = NULL;
    }
    if (pty->queue) {
        free(pty->queue);
        pty->queue = NULL;
    }
    DeleteCriticalSection(&pty->lock);
    free(pty);
}
