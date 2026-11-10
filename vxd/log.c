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
 * nvlog /follow keeps a file up to date while it happens (BAREMETAL.md).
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
 * Copies between the ring and a caller's buffer go through a 256-byte
 * chunk on the stack with interrupts on: the caller's pages may be paged
 * out, and a page fault must not happen with interrupts off.
 */
#include "vxd.h"
#include "vxdlog.h"

#define LOG_PAGES   256u                /* 1 MiB */
#define CHUNK       256u

static struct nv50_logring ring;
static u32 ring_handle;
static u32 logto, targets;
static nv_bool com1_own = NV_TRUE;      /* until vxd_log_init: as always */
static nv_bool com1_clients;

void vxd_log_init(void)
{
    unsigned long long r;
    u32 e, e9, f;
    nv_bool debugcon;
    const char *how;

    vxd_log_epoch();
    r = vmm_page_allocate(LOG_PAGES, PG_SYS, 0, 0, 0, 0, NULL, PAGEFIXED | PAGEZEROINIT);
    f = cpu_save_flags_cli();
    if ((u32)r) {
        ring_handle = (u32)r;
        nv50_logring_init(&ring, (void *)(u32)(r >> 32), LOG_PAGES << 12);
    }
    cpu_restore_flags(f);

    e9 = io_in8(0xE9);
    debugcon = e9 == 0xE9u;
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
        how = "registry";
    }
    if (!ring.buf && (targets & NV50_LOGT_RING)) targets = (targets & ~NV50_LOGT_RING) | NV50_LOGT_PORT;
    if (com1_clients) targets |= NV50_LOGT_COM1;
    if (debugcon) targets |= NV50_LOGT_DEBUGCON;
    if (com1_own) targets |= NV50_LOGT_VXD_COM1;

    if (ring.buf) os_info("log: ring of %u KB at %08x", ring.size >> 10, (u32)ring.buf);
    else os_err("log: _PageAllocate(%u pages) for the ring failed: no log ring, LOG_READ answers nothing", LOG_PAGES);
    os_info("log: LogTo %u (%s; registry error %u), port 0xE9 reads %02x: nv50.drv and nv50hal.dll to%s%s%s, "
            "the VxD to the ring%s", logto, how, e, e9, (targets & NV50_LOGT_PORT) ? " port 0xE9" : "",
            (targets & NV50_LOGT_RING) ? " the ring" : "", com1_clients ? " and COM1" : "", com1_own ? " and COM1" : "");
}

void vxd_log_fini(void)
{
    u32 f = cpu_save_flags_cli(), h = ring_handle;
    nv50_logring_init(&ring, NULL, 0);
    ring_handle = 0;
    cpu_restore_flags(f);
    if (h) vmm_page_free(h, 0);
}

nv_bool vxd_log_com1(void)
{
    return com1_own;
}

void vxd_log_put(const char *line, u32 n)
{
    u32 bol = 1;
    nv50_logring_text(&ring, vxd_log_ms(), line, n, &bol);
    nv50_logring_end(&ring, &bol);
}

u32 vxd_log_write(struct dioc_params *p)
{
    struct nv50_log_write_in in;
    struct nv50_log_write_out out;
    char chunk[CHUNK];
    u32 done = 0, bol = 1, ms, f, n;

    if (!p->in_buf || p->in_size < sizeof in) return ERROR_INVALID_PARAMETER;
    os_memcpy(&in, (const void *)p->in_buf, sizeof in);
    if (in.len > NV50_LOG_WRITE_MAX || (in.len && (!in.text_lin || in.text_lin + in.len < in.text_lin)))
        return ERROR_INVALID_PARAMETER;
    ms = vxd_log_ms();
    while (done < in.len) {
        n = in.len - done < CHUNK ? in.len - done : CHUNK;
        os_memcpy(chunk, (const void *)(in.text_lin + done), n);    /* interrupts on: may page in */
        done += n;
        f = cpu_save_flags_cli();
        nv50_logring_text(&ring, ms, chunk, n, &bol);
        if (done == in.len) nv50_logring_end(&ring, &bol);
        if (com1_clients) {
            vxd_com1_write(chunk, n);
            if (done == in.len && chunk[n - 1] != '\n') vxd_com1_write("\n", 1);
        }
        cpu_restore_flags(f);
    }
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
