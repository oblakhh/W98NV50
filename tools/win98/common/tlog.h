/* SPDX-License-Identifier: MIT */
/*
 * tlog.h - where the 32-bit test tools write their result lines: where
 * nv50.drv and nv50hal.dll write theirs (api.h "log").
 *
 * On first use the tool opens nv50core.vxd (NV50CORE_DEVICE_NAME, a handle
 * of its own) and asks with an empty LOG_WRITE which targets to use, once
 * per process. Then each line goes
 *   - to port 0xE9 when the answer has NV50_LOGT_PORT (QEMU's debugcon:
 *     the VM, where host scripts grep $VM_DIR/debugcon.log as before);
 *   - into the VxD's log ring with LOG_WRITE when it has NV50_LOGT_RING
 *     (a PC: nothing listens on port 0xE9; NVLOG.EXE reads the ring);
 *   both when it has both. When the VxD cannot be opened (not loaded),
 * refuses the code (an older VxD: ERROR_NOT_SUPPORTED or
 * ERROR_INVALID_FUNCTION) or answers no target: the port, as before.
 *
 * Header only (static inline), so each tool stays a single .c build with
 * no CRT: kernel32 only (CreateFileA, DeviceIoControl, lstrlenA). Lines
 * are whole lines ending in "\r\n" or "\n" (the VxD drops '\r' and ends a
 * missing last line); one LOG_WRITE takes at most NV50_LOG_WRITE_MAX
 * bytes, longer text is sent in pieces, split after a '\n' where one is.
 * The first use is not locked: two threads logging their first line at
 * once may both open the VxD (one handle then stays open until the exit).
 */
#ifndef NVLEGACY_TOOLS_TLOG_H
#define NVLEGACY_TOOLS_TLOG_H

#include <windows.h>
#include "nv50core/api.h"

#define TLOG_LINE 1200                  /* tlog_say's line: a prefix, wvsprintfA's 1024, "\r\n" */

static HANDLE tlog_dev = INVALID_HANDLE_VALUE;
static volatile DWORD tlog_targets;     /* NV50_LOGT_PORT | NV50_LOGT_RING; 0 until asked */

/* One string OUT for the whole piece (one VM exit, as nv50hal.dll's e9). */
static inline void tlog_port(const char *s, DWORD n)
{
    if (n) __asm__ volatile("rep outsb" : "+S"(s), "+c"(n) : "d"(0xE9) : "memory");
}

static inline DWORD tlog_write(const char *s, DWORD n, struct nv50_log_write_out *o)
{
    struct nv50_log_write_in in;
    DWORD got;
    in.text_lin = (DWORD)s;
    in.len = n;
    in.flags = 0;
    in.reserved = 0;
    if (!DeviceIoControl(tlog_dev, NV50_IOCTL_LOG_WRITE, &in, sizeof in, o, o ? sizeof *o : 0, &got, NULL))
        return GetLastError();
    return 0;
}

/* Where this process's lines go (asked once). */
static inline DWORD tlog_route(void)
{
    struct nv50_log_write_out o;
    DWORD t;
    if (tlog_targets) return tlog_targets;
    t = NV50_LOGT_PORT;
    if (tlog_dev == INVALID_HANDLE_VALUE)
        tlog_dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (tlog_dev != INVALID_HANDLE_VALUE) {
        o.targets = 0;
        if (tlog_write(NULL, 0, &o) == 0 && (o.targets & (NV50_LOGT_PORT | NV50_LOGT_RING)))
            t = o.targets & (NV50_LOGT_PORT | NV50_LOGT_RING);
        /* else an older VxD (ERROR_NOT_SUPPORTED, ERROR_INVALID_FUNCTION),
         * another error or no target: the port, as before */
    }
    if (!(t & NV50_LOGT_RING) && tlog_dev != INVALID_HANDLE_VALUE) {
        CloseHandle(tlog_dev);
        tlog_dev = INVALID_HANDLE_VALUE;
    }
    tlog_targets = t;
    return t;
}

/* `len` bytes of whole lines (len < 0: up to the terminating 0). */
static inline void tlog_line(const char *s, int len)
{
    DWORD t, n, k, e;
    if (!s) return;
    n = len < 0 ? (DWORD)lstrlenA(s) : (DWORD)len;
    if (!n) return;
    t = tlog_route();
    if (t & NV50_LOGT_PORT) tlog_port(s, n);
    if (!(t & NV50_LOGT_RING)) return;
    while (n) {
        k = n;
        if (k > NV50_LOG_WRITE_MAX) {   /* split after the last '\n' that fits, else at the limit */
            k = NV50_LOG_WRITE_MAX;
            while (k && s[k - 1] != '\n') k--;
            if (!k) k = NV50_LOG_WRITE_MAX;
        }
        e = tlog_write(s, k, NULL);
        if (e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION) {
            tlog_targets = NV50_LOGT_PORT;      /* an older VxD after all: the port from here on */
            if (!(t & NV50_LOGT_PORT)) tlog_port(s, n);
            return;
        }
        s += k;
        n -= k;
    }
}

/* prefix, text and "\r\n" as one line (one LOG_WRITE): "ddtest: " + "ok ...". */
static inline void tlog_say(const char *prefix, const char *text)
{
    char line[TLOG_LINE];
    int n = 0;
    while (prefix && *prefix && n < TLOG_LINE - 2) line[n++] = *prefix++;
    while (text && *text && n < TLOG_LINE - 2) line[n++] = *text++;
    line[n++] = '\r';
    line[n++] = '\n';
    tlog_line(line, n);
}

#endif
