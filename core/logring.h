/* SPDX-License-Identifier: MIT */
/*
 * logring.h - the log ring nv50core.vxd keeps in memory (api.h LOG_WRITE,
 * LOG_READ; tools/win98/nvlog), so a machine without QEMU's debugcon or a
 * serial cable still has the driver's log.
 *
 * One ring of text for the whole driver: the VxD's own os_log lines and
 * the lines nv50.drv and nv50hal.dll send. Each line goes in with a time
 * stamp in front ("   12.345 "), seconds and milliseconds since the VxD
 * loaded. Positions are byte counts since the ring was made (u32, they
 * wrap after 4 GiB; every comparison is modulo 2^32): `head` is where the
 * next byte goes, `oldest` the first byte still held. When a write does
 * not fit, the oldest bytes go, whole lines at a time, so `oldest` always
 * sits at the start of a line and a reader never sees half a line. A
 * reader keeps the position it read up to and asks from there next time;
 * when the writer has overtaken it, the read says how many bytes it lost.
 *
 * Portable (CLAUDE.md rule 2), no OS calls, no C library, no locking: the
 * VxD calls these with interrupts off (vxd/log.c), the tests directly
 * (core/tests/test_logring.c).
 */
#ifndef NV50CORE_LOGRING_H
#define NV50CORE_LOGRING_H

#include "nv50core/api.h"

struct nv50_logring {
    u8 *buf;        /* `size` bytes; NULL: no ring (every call is a no-op) */
    u32 size;       /* a power of two */
    u32 head;       /* position of the next byte written */
    u32 oldest;     /* position of the oldest byte held (a line start) */
    u32 lines;      /* lines written since the ring was made */
    u32 cleared;    /* times nv50_logring_clear ran */
};

/* The ring over `buf`, `size` bytes rounded down to a power of two (at
 * least 64, else no ring). Empty. */
void nv50_logring_init(struct nv50_logring *r, void *buf, u32 size);

/* Append `n` bytes of `text` as lines, each with the stamp for `ms` (the
 * time since the VxD loaded) in front. A line ends at '\n'; '\r' and NUL
 * are dropped. `*bol` is the caller's state across calls that carry one
 * message in pieces: set it to 1 before the first piece; it is 1 again
 * after a piece that ended a line. A message whose last piece did not end
 * its line is closed with nv50_logring_end. Returns the lines completed. */
u32 nv50_logring_text(struct nv50_logring *r, u32 ms, const char *text, u32 n, u32 *bol);

/* Ends a line left open by nv50_logring_text (`*bol` 0): writes '\n'. */
void nv50_logring_end(struct nv50_logring *r, u32 *bol);

/* Appends `n` bytes as they are, no stamps: text that went through
 * nv50_logring_text already (the VxD's early ring moving into the big
 * one). */
void nv50_logring_raw(struct nv50_logring *r, const char *s, u32 n);

/* Copies up to `max` bytes from position `*pos` into dst and moves `*pos`
 * past them. A `*pos` the writer has overtaken (before `oldest`) first
 * moves to `oldest` and *lost gets the bytes skipped; a `*pos` that is no
 * position of this ring (after `head`: another ring, a reload) moves to
 * `oldest` and *lost is NV50_LOG_LOST_RESET. Returns the bytes copied
 * (0 at `head`). */
u32 nv50_logring_copy(const struct nv50_logring *r, u32 *pos, u8 *dst, u32 max, u32 *lost);

/* Drops everything held: oldest = head. */
void nv50_logring_clear(struct nv50_logring *r);

/* "%u.%03u " of ms right-aligned to NV50_LOG_STAMP_LEN characters (wider
 * past 99999 s) into out, which holds at least 16; returns its length. */
#define NV50_LOG_STAMP_LEN 10u
u32 nv50_logring_stamp(u32 ms, char *out);

#endif
