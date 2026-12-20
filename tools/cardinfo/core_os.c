/* SPDX-License-Identifier: MIT */
/*
 * core_os.c - the os.h functions the report's core files need (the VBIOS
 * tables, the clock decode and the fan parser: os_log, os_memset,
 * os_memcpy, os_lock, os_unlock, os_sleep_us), for a program that links
 * no core OS layer: NV50INFO.EXE and the Open Watcom run of
 * tests/test_cardinfo.c. nv50tool has core/os/linux_vfio.c's, the fake-card
 * tests core/tests/fake_os.c's. The core's log lines go nowhere but the
 * errors and warnings, which go to stderr, or to the sink a program sets
 * (NV50INFO.EXE: port 0xE9, so that the interpreter's dry run of an
 * unported opcode does not print on the owner's screen); CI_OS_QUIET drops
 * those too.
 */
#include "os/os.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static enum os_log_level level = OS_LOG_WARN;
static void (*sink)(const char *line);

void os_log_set_level(enum os_log_level lvl) { level = lvl; }

/* the lines to `fn` (one line, its newline included) instead of stderr */
void ci_os_log_sink(void (*fn)(const char *line)) { sink = fn; }

void os_log(enum os_log_level lvl, const char *fmt, ...)
{
#if defined(CI_OS_QUIET)
    (void)lvl;
    (void)fmt;
#else
    va_list ap;
    if (lvl > level) return;
    va_start(ap, fmt);
    if (sink) {
        char line[240];
        strcpy(line, lvl == OS_LOG_ERR ? "[E] " : "[W] ");
        vsnprintf(line + 4, sizeof line - 6u, fmt, ap);
        strcat(line, "\n");
        sink(line);
    } else {
        fputs(lvl == OS_LOG_ERR ? "[E] " : "[W] ", stderr);
        vfprintf(stderr, fmt, ap);
        fputc('\n', stderr);
    }
    va_end(ap);
#endif
}

void os_memset(void *p, int c, u32 n) { memset(p, c, n); }
void os_memcpy(void *d, const void *s, u32 n) { memcpy(d, s, n); }
void os_lock(void) { }
void os_unlock(void) { }
void os_sleep_us(u32 us) { (void)us; }      /* therm.c's waits; the report calls none of them */
void os_panic(const char *why) { fprintf(stderr, "PANIC: %s\n", why); }
