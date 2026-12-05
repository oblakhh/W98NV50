/* SPDX-License-Identifier: MIT */
/*
 * log.c - the VxD's log ring and where each part of the driver logs
 * (api.h "log", core/logring.h).
 *
 * The ring: LOG_PAGES pages of _PageAllocate(PG_SYS, PAGEFIXED), locked,
 * so os_log may write it at interrupt time; os_log puts every line it
 * formats there (interrupts off around it, as for COM1), LOG_WRITE the
 * lines nv50.drv and nv50hal.dll send, LOG_READ hands it to nvlog. Memory
 * does not survive a reboot (warm or cold: the pages are wherever VMM put
 * them this boot, and the BIOS and Windows' own start use the RAM before
 * the VxD loads again), so there is no "the last boot's log"; for a hang,
 * nvlog /follow keeps a file up to date while it happens
 * (install/BAREMETAL.md).
 *
 * The targets: LogTo (api.h NV50_LOGTO_*, HKLM\Software\nvlegacy\nv50)
 * and whether port 0xE9 reads back 0xE9. QEMU's debugcon device
 * (hw/char/debugcon.c) answers reads with its "readback" property,
 * default 0xE9; run-win98.sh's -debugcon makes one at 0xE9 with that
 * default. On a PC nothing decodes port 0xE9 and the read returns 0xFF
 * (the bus's idle level). Automatic (LogTo 0 or absent): the debugcon
 * there, the VM as before (clients on 0xE9, the VxD on COM1); else the
 * clients into the ring and the VxD off COM1, whose UART would make every
 * character wait ~87 us with interrupts off (115200 baud) when one is
 * enabled, and which Windows' serial driver owns on a PC.
 *
 * Lines before vxd_log_init (the control messages before Device_Init,
 * when _PageAllocate cannot be called yet) go into a small static early
 * ring, which vxd_log_init moves into the big one; the port 0xE9 test runs
 * at the first line, so those lines too go to COM1 only under QEMU.
 *
 * Copies between the ring and a caller's buffer go through a 256-byte
 * chunk on the stack with interrupts on: the caller's pages may be paged
 * out, and a page fault must not happen with interrupts off.
 */
#include "vxd.h"
#include "vxdlog.h"

/* 4 MiB: on a PC the HAL's detail lines come here, and one d3dtest run
 * writes 1 MiB of them (2500 surfaces, 230 contexts: the test PC, 2026-11-15),
 * which a 1 MiB ring lost the start of even under nvlog /follow */
#define LOG_PAGES   1024u
#define CHUNK       256u
#define EARLY       2048u

static struct nv50_logring ring;
static u32 ring_handle;
static u32 logto, targets, e9;
static nv_bool early_done, debugcon, com1_own, com1_clients;
static u8 early_buf[EARLY];

/* At the first line (interrupts off: os_log's): time 0, the early ring,
 * the port 0xE9 test. */
static void early_init(void)
{
    if (early_done) return;
    early_done = NV_TRUE;
    vxd_log_epoch();
    nv50_logring_init(&ring, early_buf, EARLY);
    e9 = io_in8(0xE9);
    debugcon = e9 == 0xE9u;
    com1_own = debugcon;
}

void vxd_log_init(void)
{
    struct nv50_logring big;
    unsigned long long r;
    u8 tmp[CHUNK];
    u32 e, f, pos, n, lost, early_lines;
    const char *how;

    f = cpu_save_flags_cli();
    early_init();
    cpu_restore_flags(f);
    r = vmm_page_allocate(LOG_PAGES, PG_SYS, 0, 0, 0, 0, NULL, PAGEFIXED | PAGEZEROINIT);
    f = cpu_save_flags_cli();
    early_lines = ring.lines;
    if ((u32)r) {
        ring_handle = (u32)r;
        nv50_logring_init(&big, (void *)(u32)(r >> 32), LOG_PAGES << 12);
        pos = ring.oldest;
        while ((n = nv50_logring_copy(&ring, &pos, tmp, sizeof tmp, &lost)) != 0)
            nv50_logring_raw(&big, (const char *)tmp, n);
        big.lines = ring.lines;         /* lines the early ring dropped count too */
        ring = big;
    }
    cpu_restore_flags(f);

    e = vxd_reg_number("LogTo", &logto);
    if (e) logto = 0;
    if (!logto) {
        com1_own = debugcon;
        targets = debugcon ? NV50_LOGT_PORT : NV50_LOGT_RING;
        com1_clients = NV_FALSE;
        how = debugcon ? "automatic, QEMU's debugcon" : "automatic, no debugcon";
    } else {
        com1_own = (logto & NV50_LOGTO_PORT) != 0;
        targets = logto & (NV50_LOGT_PORT | NV50_LOGT_RING);
        com1_clients = (logto & NV50_LOGTO_COM1) != 0;
        if (com1_clients) targets |= NV50_LOGT_RING;    /* the copy to COM1 happens in LOG_WRITE */
        how = "registry";
    }
    /* without the big ring the clients' lines would only crowd the early
     * one: the port, as before */
    if (!ring_handle && (targets & NV50_LOGT_RING)) targets = (targets & ~NV50_LOGT_RING) | NV50_LOGT_PORT;
    if (com1_clients) targets |= NV50_LOGT_COM1;
    if (debugcon) targets |= NV50_LOGT_DEBUGCON;
    if (com1_own) targets |= NV50_LOGT_VXD_COM1;

    if (ring_handle) os_info("log: ring of %u KB at %08x (%u line(s) before it)", ring.size >> 10, (u32)ring.buf, early_lines);
    else os_err("log: _PageAllocate(%u pages) for the ring failed: only the early ring of %u bytes", LOG_PAGES, ring.size);
    os_info("log: LogTo %u (%s; registry error %u), port 0xE9 reads %02x: nv50.drv and nv50hal.dll to%s%s%s, "
            "the VxD to the ring%s", logto, how, e, e9, (targets & NV50_LOGT_PORT) ? " port 0xE9" : "",
            (targets & NV50_LOGT_RING) ? " the ring" : "", com1_clients ? " and COM1" : "", com1_own ? " and COM1" : "");
}

void vxd_log_fini(void)
{
    u32 f = cpu_save_flags_cli(), h = ring_handle;
    nv50_logring_init(&ring, NULL, 0);  /* early_done stays set: no ring from here on */
    ring_handle = 0;
    cpu_restore_flags(f);
    if (h) vmm_page_free(h, 0);
}

nv_bool vxd_log_com1(void)
{
    early_init();
    return com1_own;
}

void vxd_log_put(const char *line, u32 n)
{
    u32 bol = 1;
    early_init();
    nv50_logring_text(&ring, vxd_log_ms(), line, n, &bol);
    nv50_logring_end(&ring, &bol);
}

/* nv50.drv's start report (drv16/design.md 13): a LOG_WRITE whose text
 * begins with START_PREFIX is also kept here, up to START_MAX - 1
 * characters, until ioctl.c takes it (vxd_log_take_start) for the
 * registry (registry.c vxd_start_report). */
#define START_PREFIX "nv50drv: start: "
#define START_MAX   256u
static char start_line[START_MAX];
static u32 start_len;

static nv_bool is_start(const char *b)
{
    u32 i;
    for (i = 0; i < sizeof START_PREFIX - 1; i++)
        if (b[i] != START_PREFIX[i]) return NV_FALSE;
    return NV_TRUE;
}

u32 vxd_log_take_start(char *out, u32 max)
{
    u32 n = start_len < max - 1 ? start_len : max - 1;
    os_memcpy(out, start_line, n);
    out[n] = 0;
    start_len = 0;
    return n;
}

/* One piece of a LOG_WRITE into the ring (and COM1), interrupts off. */
static void commit(u32 ms, const char *s, u32 n, u32 *bol, nv_bool last)
{
    u32 f = cpu_save_flags_cli();
    nv50_logring_text(&ring, ms, s, n, bol);
    if (last) nv50_logring_end(&ring, bol);
    if (com1_clients) {
        if (n) vxd_com1_write(s, n);
        if (last && (!n || s[n - 1] != '\n')) vxd_com1_write("\n", 1);
    }
    cpu_restore_flags(f);
}

/* The caller's text comes over in CHUNK pieces with interrupts on (it may
 * page in, and another thread's LOG_WRITE or an interrupt's os_log may
 * come in between); each commit ends at a line end, the rest of the piece
 * waits in front of the next one, so nothing lands inside a line. Only a
 * line longer than CHUNK goes in two commits. */
u32 vxd_log_write(struct dioc_params *p)
{
    struct nv50_log_write_in in;
    struct nv50_log_write_out out;
    char buf[2 * CHUNK];
    u32 done = 0, have = 0, bol = 1, ms, n, i, cut;

    if (!p->in_buf || p->in_size < sizeof in) return ERROR_INVALID_PARAMETER;
    os_memcpy(&in, (const void *)p->in_buf, sizeof in);
    if (in.len > NV50_LOG_WRITE_MAX || (in.len && (!in.text_lin || in.text_lin + in.len < in.text_lin)))
        return ERROR_INVALID_PARAMETER;
    ms = vxd_log_ms();
    start_len = 0;
    while (done < in.len) {
        n = in.len - done < CHUNK ? in.len - done : CHUNK;
        os_memcpy(buf + have, (const void *)(in.text_lin + done), n);   /* interrupts on: may page in */
        if (!done && n >= sizeof START_PREFIX - 1 && is_start(buf)) {
            /* the line, without the prefix and the line end */
            for (i = sizeof START_PREFIX - 1; i < n && buf[i] != '\n' && buf[i] != '\r' && start_len < START_MAX - 1; i++)
                start_line[start_len++] = buf[i];
        }
        done += n;
        have += n;
        if (done == in.len) break;
        for (cut = have; cut && buf[cut - 1] != '\n'; cut--)
            ;
        if (have - cut >= CHUNK) cut = have;        /* the open line is a piece long: it goes too */
        if (!cut) continue;                         /* have < CHUNK: room for the next piece */
        commit(ms, buf, cut, &bol, NV_FALSE);
        for (i = cut; i < have; i++) buf[i - cut] = buf[i];
        have -= cut;
    }
    if (in.len) commit(ms, buf, have, &bol, NV_TRUE);
    if (!p->out_buf) return 0;          /* the answer is optional */
    if (p->out_size < sizeof out) return ERROR_INSUFFICIENT_BUFFER;
    out.targets = targets;
    out.logto = logto;
    out.head = ring.head;
    out.size = ring.size;
    os_memcpy((void *)p->out_buf, &out, sizeof out);
    if (p->bytes_returned) *(u32 *)p->bytes_returned = sizeof out;
    return 0;
}

u32 vxd_log_read(struct dioc_params *p)
{
    struct nv50_log_read_in in;
    struct nv50_log_read_out out;
    u8 chunk[CHUNK];
    u32 cap, count = 0, pos, next, lost, f, n, want;
    nv_bool started = NV_FALSE;

    if (!p->in_buf || p->in_size < sizeof in) return ERROR_INVALID_PARAMETER;
    os_memcpy(&in, (const void *)p->in_buf, sizeof in);
    if (!p->out_buf || p->out_size < sizeof out) return ERROR_INSUFFICIENT_BUFFER;
    cap = p->out_size - sizeof out;
    os_memset(&out, 0, sizeof out);
    f = cpu_save_flags_cli();
    pos = (in.flags & NV50_LOGR_OLDEST) ? ring.oldest : in.from;
    cpu_restore_flags(f);
    out.first = pos;
    for (;;) {
        want = cap - count < CHUNK ? cap - count : CHUNK;
        next = pos;
        f = cpu_save_flags_cli();
        n = want ? nv50_logring_copy(&ring, &next, chunk, want, &lost) : 0;
        cpu_restore_flags(f);
        if (!want) break;
        if (!started) {
            started = NV_TRUE;
            out.first = next - n;
            out.lost = lost;
        } else if (lost) {
            break;                      /* overtaken between two chunks: stop before the gap */
        }
        if (!n) break;
        os_memcpy((void *)(p->out_buf + sizeof out + count), chunk, n);     /* interrupts on */
        count += n;
        pos = next;
    }
    f = cpu_save_flags_cli();
    out.head = ring.head;
    if (in.flags & NV50_LOGR_CLEAR) nv50_logring_clear(&ring);
    out.oldest = ring.oldest;
    out.size = ring.size;
    out.lines = ring.lines;
    cpu_restore_flags(f);
    out.count = count;
    out.next = out.first + count;
    out.targets = targets;
    out.logto = logto;
    os_memcpy((void *)p->out_buf, &out, sizeof out);
    if (p->bytes_returned) *(u32 *)p->bytes_returned = sizeof out + count;
    if (in.flags & NV50_LOGR_CLEAR) os_info("log: cleared by LOG_READ (%u lines written since load)", out.lines);
    return 0;
}
