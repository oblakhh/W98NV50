/* SPDX-License-Identifier: MIT */
/*
 * pkg.h - what the card-information package is made of, apart from the
 * card: a growing text buffer with a small formatter, SHA-256, CRC-32 and a
 * stored (uncompressed) ZIP writer. No library beyond the C library's
 * malloc, realloc, free, memcpy and memset (tools/cardinfo/README.md).
 *
 * Portable C in the Open Watcom subset (CLAUDE.md rule 2): the same code
 * runs in nv50tool on Linux and in NV50INFO.EXE under DOS/32A.
 */
#ifndef CARDINFO_PKG_H
#define CARDINFO_PKG_H

#include "nv50core/types.h"
#include <stdarg.h>

/* A byte buffer that grows. On a failed allocation `oom` is set and every
 * later append is dropped: the caller checks oom once at the end. */
struct ci_buf {
    char *p;
    u32 len, cap;
    int oom;
};

void ci_buf_init(struct ci_buf *b);
void ci_buf_free(struct ci_buf *b);
void ci_put(struct ci_buf *b, const void *data, u32 len);
void ci_puts(struct ci_buf *b, const char *s);
/* A printf subset with the same meaning under GCC and Open Watcom, where
 * u32 is unsigned int and unsigned long: %s, %c, %u and %x (a u32
 * argument), %d (an s32), %%, with the flags '-' and '0' and a width.
 * Pass u32 and s32 values (cast literals). */
void ci_printf(struct ci_buf *b, const char *fmt, ...);
void ci_vprintf(struct ci_buf *b, const char *fmt, va_list ap);
/* `len` bytes of text into `b`, every line of it at most `width`
 * characters: a longer line is broken at its last space that fits, the
 * continuation lines indented by the line's own indent and two more. A
 * word longer than a line is cut. NV50INFO's screen: width 79 */
void ci_wrap(struct ci_buf *b, const char *s, u32 len, u32 width);

/* CRC-32 as ZIP and zlib use it (polynomial 0xedb88320): start with 0 */
u32  ci_crc32(u32 crc, const u8 *p, u32 len);

/* SHA-256 (FIPS 180-4) of a buffer, and its 64 lower-case hex digits */
void ci_sha256(const u8 *p, u32 len, u8 out[32]);
void ci_sha256_hex(const u8 *p, u32 len, char out[65]);

/* One file of a stored ZIP: its name inside the archive ('/' between
 * folders) and its bytes */
struct ci_zip_entry {
    const char *name;
    const u8 *data;
    u32 len;
};

/* A ZIP of the entries, each stored (method 0) with its CRC-32, version
 * 1.0 to extract, no data descriptors and no extra fields, appended to
 * `out`. dos_date and dos_time are the MS-DOS encodings
 * (ci_dos_date/ci_dos_time). 0, or -1 when a size does not fit. */
int  ci_zip(struct ci_buf *out, const struct ci_zip_entry *e, u32 n, u16 dos_time, u16 dos_date);
u16  ci_dos_date(u32 year, u32 month, u32 day);       /* 1980-01-01 for an unknown date */
u16  ci_dos_time(u32 hour, u32 minute, u32 second);

#endif /* CARDINFO_PKG_H */
