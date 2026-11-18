/* SPDX-License-Identifier: MIT */
/*
 * nvinput.c - nvinput.vxd: keyboard and mouse input injected at the
 * virtual-device level, for the test tools (nvagent's VxD path;
 * tools/remote/README.md "Input through nvinput.vxd").
 *
 * Why a VxD: keybd_event/mouse_event enter above VKD and VMOUSE, where
 * DirectInput on Windows 9x does not look (seen 2026-11-12: Motorhead
 * ignores nvagent's keybd_event keys, QEMU's sendkey reaches it). VKD's
 * Force_Keys and VMOUSE's Post_*_Pointer_Message put scan codes and mouse
 * packets where the keyboard and mouse interrupts put theirs.
 *
 * Owner's decision 2026-11-10: a separate dynamic VxD, shipped only with
 * the test tools (BENCH\), loaded by nvagent with CreateFile on the file
 * and unloaded when its last handle closes. nv50core.vxd and api.h are not
 * involved. Interface: nvinput.h. Build: Makefile (the same Watcom recipe
 * and w9xfix as vxd/Makefile; vxd/vmm9x.h for the DDB, the DIOCParams
 * block and the control message numbers; nothing of vxd/vmm9x.c).
 *
 * The register conventions of the three services are from the DDK
 * documentation and not yet seen working (SOURCES.md), so every call
 *   - goes only to a service the device's own DDB lists (service count,
 *     found by walking VMM's DDB list at load), on a device whose
 *     Get_Version answers: no "invalid VxD service" crash for a service
 *     a Windows version lacks;
 *   - is wrapped in pushad/popad, so a service that changes more
 *     registers than documented cannot corrupt ours, and loads every
 *     register the documented and the recalled conventions name (EBX =
 *     system VM, EDX = a zeroed MOUSE_INSTANCE for VMOUSE), with the rest
 *     zeroed;
 *   - is logged before it is made (port 0xE9 when QEMU's debugcon answers,
 *     so a crash in the VM leaves the last line on the host) and after it
 *     with what came back (the log ring, which nvagent copies into
 *     C:\NVAGENT.LOG after every request).
 * Requests are validated before anything is called; buffers are static;
 * no time-outs, no allocation, no timing: one call per request, the agent
 * sleeps in ring 3 between them. Nothing goes to COM1 (nv50core.vxd's and
 * Windows' serial port).
 */
#include "vmm9x.h"
#include "nvinput.h"

#define NVI_MAJOR 1
#define NVI_MINOR 0

/* Device ids and services (RBIL r61 tables 01265, 01275, 01276; SOURCES.md) */
#define VXD_ID_VMD                          0x000Cu   /* VMD / VMOUSE */
#define VXD_ID_VKD                          0x000Du
#define VKD_Force_Keys                      0x0007u
#define VMD_Post_Pointer_Message            0x0003u
#define VMD_Post_Absolute_Pointer_Message   0x000Bu
#define VMM_GetDDBList                      0x013Fu

/* VMD_Post_Pointer_Message AL button bits, measured in the VM 2026-11-13
 * (inputtest, DirectInput mouse): bit 5 = left (DI button 0), bit 4 =
 * right (button 1), bit 3 = middle (button 2), bit 2 = button 4 (3). The
 * DDK pages read earlier had right and middle the other way round. */
#define VMD_B1   0x20u
#define VMD_B2   0x10u
#define VMD_B3   0x08u

static void nvi_control(void);
u32 __cdecl nvinput_control(u32 msg, u32 vm, u32 ecx, u32 edx, u32 esi, u32 edi);

/* Exported as ordinal 1 (Makefile: export NVINPUT_DDB.1). Device id
 * Undefined_Device_ID: a dynamic VxD reached only through DeviceIoControl
 * needs none (an id serves other VxDs calling its services and the INT 2Fh
 * AX=1684h API entry, neither of which exists here), and a made-up id
 * could collide with some third-party VxD's and make VMM refuse one of the
 * two. The name is what \\.\NVINPUT finds once it is loaded. */
struct vxd_ddb NVINPUT_DDB = {
    0, DDB_SDK_VERSION_95, VXD_ID_UNDEFINED, NVI_MAJOR, NVI_MINOR, 0,
    { 'N', 'V', 'I', 'N', 'P', 'U', 'T', ' ' },
    UNDEFINED_INIT_ORDER,
    (u32)nvi_control, 0, 0, 0, 0, 0, 0, 0, 0,
    DDB_SIG_PREV, sizeof(struct vxd_ddb), { DDB_SIG_RSV1, DDB_SIG_RSV2, DDB_SIG_RSV3 }
};

static u32 have, vkd_ver, vmd_ver, vkd_svcs, vmd_svcs, calls, sys_vm;
static nv_bool debugcon, probed;
static u8 keybuf[NVINPUT_MAX_SCAN];
/* VMD_Post_Pointer_Message wants EDX = the MOUSE_INSTANCE of the device the
 * packet comes from (Win95 DDK: 40 bytes, MI_Flags first). We are no mouse
 * minidriver and have none, so EDX points at this zeroed block: whatever
 * VMOUSE reads from it is in bounds and zero (no flags, no callbacks).
 * 64 bytes, more than the documented 40. */
static u32 mouse_inst[16];

/* ------------------------------------------------------------ service wrappers
 * __cdecl, naked: pushad, load the registers from the arguments (at
 * [esp+36] on: 32 bytes of pushad, then the return address), the dynalink
 * (int 20h; dw service; dw device), the results into the saved EAX
 * ([esp+28]) and the caller's out pointers, popad. */

/* Get_Version (service 0) of VKD / VMD: 1 and *ver = EAX when the device
 * answers, 0 when VMM returns carry (device not loaded). */
__declspec(naked) static u32 __cdecl svc_vkd_get_version(u32 *ver)
{
    (void)ver;
    _asm {
        pushad
        xor     eax, eax
        int     20h
        dw      0x0000
        dw      0x000D
        jc      vkd_absent
        mov     edx, [esp+36]
        mov     [edx], eax
        mov     dword ptr [esp+28], 1
        popad
        ret
    vkd_absent:
        mov     dword ptr [esp+28], 0
        popad
        ret
    }
}

__declspec(naked) static u32 __cdecl svc_vmd_get_version(u32 *ver)
{
    (void)ver;
    _asm {
        pushad
        xor     eax, eax
        int     20h
        dw      0x0000
        dw      0x000C
        jc      vmd_absent
        mov     edx, [esp+36]
        mov     [edx], eax
        mov     dword ptr [esp+28], 1
        popad
        ret
    vmd_absent:
        mov     dword ptr [esp+28], 0
        popad
        ret
    }
}

/* VMM_GetDDBList (VMM 013Fh, Win95 DDK): EAX = the first DDB of VMM's
 * device list, linked through DDB_Next (offset 0), 0 at the end. */
__declspec(naked) static u32 __cdecl svc_get_ddb_list(void)
{
    _asm {
        pushad
        xor     eax, eax
        int     20h
        dw      0x013F
        dw      0x0001
        mov     [esp+28], eax
        popad
        ret
    }
}

/* VKD_Force_Keys (VKD 0007h). Windows 3.1 DDK: ESI = scan codes, ECX =
 * their count; carry set when VKD's buffer overflowed, ECX = the codes
 * that did not fit; "uses flags"; the keys go to the focus VM. EBX = the
 * system VM as well (the README's recollection had it; harmless if
 * unused). Returns the carry, *left = ECX after the call. */
__declspec(naked) static u32 __cdecl svc_force_keys(const u8 *buf, u32 n, u32 vm, u32 *left)
{
    (void)buf; (void)n; (void)vm; (void)left;
    _asm {
        pushad
        mov     esi, [esp+36]
        mov     ecx, [esp+40]
        mov     ebx, [esp+44]
        xor     eax, eax
        xor     edx, edx
        xor     edi, edi
        int     20h
        dw      0x0007
        dw      0x000D
        setc    al
        movzx   eax, al
        mov     edx, [esp+48]
        mov     [edx], ecx
        mov     [esp+28], eax
        popad
        ret
    }
}

/* VMD_Post_Pointer_Message (VMD 0003h). Win95 DDK: ESI = delta x, EDI =
 * delta y (mickeys), AL = button state (VMD_B*), EDX = MOUSE_INSTANCE;
 * returns with carry clear. Returns the carry. */
__declspec(naked) static u32 __cdecl svc_post_rel(s32 x, s32 y, u32 al, u32 inst, u32 vm)
{
    (void)x; (void)y; (void)al; (void)inst; (void)vm;
    _asm {
        pushad
        mov     esi, [esp+36]
        mov     edi, [esp+40]
        mov     eax, [esp+44]
        mov     edx, [esp+48]
        mov     ebx, [esp+52]
        xor     ecx, ecx
        int     20h
        dw      0x0003
        dw      0x000C
        setc    al
        movzx   eax, al
        mov     [esp+28], eax
        popad
        ret
    }
}

/* VMD_Post_Absolute_Pointer_Message (VMD 000Bh). Win95 DDK: ESI = x, EDI =
 * y (0..65535), AL = button state; "does nothing if called from a
 * non-system VM" (an ioctl runs in the system VM); carry clear. EDX = the
 * same zeroed MOUSE_INSTANCE (not documented for this one). */
__declspec(naked) static u32 __cdecl svc_post_abs(s32 x, s32 y, u32 al, u32 inst, u32 vm)
{
    (void)x; (void)y; (void)al; (void)inst; (void)vm;
    _asm {
        pushad
        mov     esi, [esp+36]
        mov     edi, [esp+40]
        mov     eax, [esp+44]
        mov     edx, [esp+48]
        mov     ebx, [esp+52]
        xor     ecx, ecx
        int     20h
        dw      0x000B
        dw      0x000C
        setc    al
        movzx   eax, al
        mov     [esp+28], eax
        popad
        ret
    }
}

/* ------------------------------------------------------------ log
 * Lines "nvinput: [ms] text\n" into a 4 KB ring that LOG empties (nvagent
 * after every request), and to port 0xE9 when QEMU's debugcon answers
 * there (vxd/log.c's test: a PC reads 0xFF). Task time only: every caller
 * is the control procedure. */
#define LOG_SIZE 4096u
static char log_buf[LOG_SIZE];
static u32 log_len, log_lost;
static char line[192];
static u32 line_n;

static void lc(char c)
{
    if (line_n < sizeof line - 1) line[line_n++] = c;
}

static void ls(const char *s)
{
    while (*s) lc(*s++);
}

static void lx(u32 v, u32 digits)
{
    static const char hex[] = "0123456789abcdef";
    while (digits--) lc(hex[(v >> (4 * digits)) & 0xFu]);
}

static void lu(u32 v)
{
    char b[12];
    u32 n = 0;
    do {
        b[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n) lc(b[--n]);
}

static void ld(s32 v)
{
    if (v < 0) {
        lc('-');
        lu((u32)0 - (u32)v);
    } else {
        lu((u32)v);
    }
}

static void lbegin(void)
{
    line_n = 0;
    ls("nvinput: [");
    lu(vmm_get_system_time());
    ls("] ");
}

/* ring: also into the ring; else port 0xE9 only (the line before a call) */
static void lend(nv_bool ring)
{
    u32 i, f;
    line[line_n++] = '\n';
    f = cpu_save_flags_cli();
    if (debugcon)
        for (i = 0; i < line_n; i++) io_out8(0xE9, (u8)line[i]);
    if (ring) {
        if (log_len + line_n <= LOG_SIZE) {
            for (i = 0; i < line_n; i++) log_buf[log_len + i] = line[i];
            log_len += line_n;
        } else {
            log_lost += line_n;
        }
    }
    cpu_restore_flags(f);
    line_n = 0;
}

/* ------------------------------------------------------------ load */
/* the DDB's 8-character name, trailing blanks dropped */
static void lname(const struct vxd_ddb *d)
{
    u32 i, n = 8;
    while (n && d->name[n - 1] == ' ') n--;
    for (i = 0; i < n; i++) lc(d->name[i] >= ' ' && d->name[i] < 127 ? d->name[i] : '?');
}

/* VKD's and VMD's DDBs from VMM's device list. Every link must point into
 * the system arena (VxDs live at C0000000 and up); the walk stops at the
 * first that does not, or after 1024 devices. */
static void find_ddbs(void)
{
    u32 p, n = 0, f, vkd = 0, vmd = 0;
    const struct vxd_ddb *d;
    p = svc_get_ddb_list();
    lbegin();
    ls("VMM_GetDDBList: first DDB ");
    lx(p, 8);
    /* The list's head is VMM's own DDB (id 1, "VMM"). If EAX was not the
     * result after all, it is whatever VMM left there: refuse to walk
     * rather than follow it (one read of a pointer in the system arena is
     * the whole risk). Without the walk no service is ever called. */
    if (p < 0xC0000000u || ((const struct vxd_ddb *)p)->device_id != VXD_ID_VMM ||
        ((const struct vxd_ddb *)p)->name[0] != 'V' || ((const struct vxd_ddb *)p)->name[1] != 'M' ||
        ((const struct vxd_ddb *)p)->name[2] != 'M') {
        ls(": not VMM's DDB, no walk: keys and mouse refused");
        lend(NV_TRUE);
        return;
    }
    ls(", VMM's");
    lend(NV_TRUE);
    f = cpu_save_flags_cli();           /* no dynamic load changes the list meanwhile */
    while (p && n < 1024u) {
        if (p < 0xC0000000u) break;
        d = (const struct vxd_ddb *)p;
        if (d->device_id == VXD_ID_VKD && !vkd) vkd = p;
        if (d->device_id == VXD_ID_VMD && !vmd) vmd = p;
        p = d->next;
        n++;
    }
    cpu_restore_flags(f);
    lbegin();
    ls("DDB list: ");
    lu(n);
    ls(" device(s)");
    if (p) {
        ls(", stopped at link ");
        lx(p, 8);
        ls(p < 0xC0000000u ? " (outside the system arena)" : " (1024 devices)");
    }
    lend(NV_TRUE);
    for (f = 0; f < 2; f++) {
        p = f ? vmd : vkd;
        lbegin();
        ls(f ? "VMD" : "VKD");
        if (p) {
            d = (const struct vxd_ddb *)p;
            ls(": DDB at ");
            lx(p, 8);
            ls(", name \"");
            lname(d);
            ls("\", version ");
            lu(d->major_version);
            lc('.');
            lu(d->minor_version);
            ls(", ");
            lu(d->service_count);
            ls(" service(s)");
            if (f) vmd_svcs = d->service_count;
            else vkd_svcs = d->service_count;
        } else {
            ls(": no DDB with that id");
        }
        lend(NV_TRUE);
    }
}

static void probe(u32 msg)
{
    u32 ok;
    probed = NV_TRUE;
    debugcon = io_in8(0xE9) == 0xE9u;
    sys_vm = vmm_get_sys_vm_handle();
    lbegin();
    ls("nvinput.vxd ");
    lu(NVI_MAJOR);
    lc('.');
    lu(NVI_MINOR);
    ls(msg == DEVICE_INIT ? ": static load" : ": dynamic load");
    ls(", interface ");
    lu(NVINPUT_VERSION);
    ls(", sys VM ");
    lx(sys_vm, 8);
    ls(debugcon ? ", port 0xE9 is QEMU's debugcon" : ", no debugcon");
    lend(NV_TRUE);

    ok = svc_vkd_get_version(&vkd_ver);
    if (!ok) vkd_ver = 0;
    lbegin();
    ls("VKD Get_Version: ");
    if (ok) {
        ls("EAX ");
        lx(vkd_ver, 8);
    } else {
        ls("carry (not loaded)");
    }
    lend(NV_TRUE);
    if (ok) have |= NVINPUT_HAVE_KEYS;
    ok = svc_vmd_get_version(&vmd_ver);
    if (!ok) vmd_ver = 0;
    lbegin();
    ls("VMD Get_Version: ");
    if (ok) {
        ls("EAX ");
        lx(vmd_ver, 8);
    } else {
        ls("carry (not loaded)");
    }
    lend(NV_TRUE);
    if (ok) have |= NVINPUT_HAVE_MOUSE | NVINPUT_HAVE_ABS;

    find_ddbs();
    if (vkd_svcs <= VKD_Force_Keys) have &= ~NVINPUT_HAVE_KEYS;
    if (vmd_svcs <= VMD_Post_Pointer_Message) have &= ~NVINPUT_HAVE_MOUSE;
    if (vmd_svcs <= VMD_Post_Absolute_Pointer_Message) have &= ~NVINPUT_HAVE_ABS;
    if (debugcon) have |= NVINPUT_HAVE_DEBUGCON;
    lbegin();
    ls("ready: keys ");
    ls((have & NVINPUT_HAVE_KEYS) ? "yes" : "NO");
    ls(", mouse relative ");
    ls((have & NVINPUT_HAVE_MOUSE) ? "yes" : "NO");
    ls(", mouse absolute ");
    ls((have & NVINPUT_HAVE_ABS) ? "yes" : "NO");
    lend(NV_TRUE);
}

/* ------------------------------------------------------------ requests */
static void copy(void *d, const void *s, u32 n)
{
    u8 *p = (u8 *)d;
    const u8 *q = (const u8 *)s;
    while (n--) *p++ = *q++;
}

/* a caller's buffer of n bytes: not 0, not wrapping, below the system arena */
static nv_bool user_buf(u32 addr, u32 n)
{
    return addr != 0 && addr + n >= addr && addr + n <= 0xC0000000u;
}

static u32 request(const struct dioc_params *p, void *in, u32 size)
{
    if (p->in_size < size || !user_buf(p->in_buf, size)) return ERROR_INVALID_PARAMETER;
    copy(in, (const void *)p->in_buf, size);
    return 0;
}

static u32 reply(const struct dioc_params *p, const void *data, u32 size)
{
    if (p->out_size < size || !user_buf(p->out_buf, size)) return ERROR_INSUFFICIENT_BUFFER;
    copy((void *)p->out_buf, data, size);
    if (p->bytes_returned) *(u32 *)p->bytes_returned = size;     /* VWIN32's, as vxd/ioctl.c writes it */
    return 0;
}

static u32 refuse(const char *what, u32 e)
{
    lbegin();
    ls("refused: ");
    ls(what);
    lend(NV_TRUE);
    return e;
}

static u32 do_keys(const struct dioc_params *p)
{
    struct nvinput_keys in;
    struct nvinput_result out;
    u32 e, i, n, cf, left = 0;
    if ((e = request(p, &in, sizeof in)) != 0) return refuse("keys: short or bad input buffer", e);
    if (!(have & NVINPUT_HAVE_KEYS)) return refuse("keys: VKD_Force_Keys was not found at load", ERROR_NOT_SUPPORTED);
    n = in.count;
    if (n < 1 || n > NVINPUT_MAX_SCAN) return refuse("keys: count not 1..16", ERROR_INVALID_PARAMETER);
    for (i = 0; i < n; i++) {
        u8 c = in.scan[i];
        if (c == 0x00 || c == 0xFF) return refuse("keys: scan code 00 or ff", ERROR_INVALID_PARAMETER);
        if ((c == 0xE0 || c == 0xE1) && i == n - 1) return refuse("keys: prefix as the last byte", ERROR_INVALID_PARAMETER);
        keybuf[i] = c;
    }
    calls++;
    lbegin();
    ls("#");
    lu(calls);
    ls(" VKD_Force_Keys ESI=");
    lx((u32)keybuf, 8);
    ls(" ECX=");
    lu(n);
    ls(":");
    for (i = 0; i < n; i++) {
        lc(' ');
        lx(keybuf[i], 2);
    }
    lend(NV_FALSE);                     /* port 0xE9 only: the last word if it crashes */
    cf = svc_force_keys(keybuf, n, sys_vm, &left);
    lbegin();
    ls("#");
    lu(calls);
    ls(" VKD_Force_Keys");
    for (i = 0; i < n; i++) {
        lc(' ');
        lx(keybuf[i], 2);
    }
    ls(" -> CF ");
    lu(cf);
    ls(", ECX ");
    lu(left);
    if (!cf) {
        left = 0;
    } else if (left > n) {
        ls(" (more than given: all treated as not taken)");
        left = n;
    }
    lend(NV_TRUE);
    out.carry = cf;
    out.left = left;
    out.al = 0;
    out.seq = calls;
    return reply(p, &out, sizeof out);
}

static u32 do_mouse(const struct dioc_params *p)
{
    struct nvinput_mouse in;
    struct nvinput_result out;
    u32 e, al, cf;
    nv_bool abs;
    if ((e = request(p, &in, sizeof in)) != 0) return refuse("mouse: short or bad input buffer", e);
    if (in.kind != NVINPUT_MOUSE_REL && in.kind != NVINPUT_MOUSE_ABS) return refuse("mouse: kind", ERROR_INVALID_PARAMETER);
    abs = in.kind == NVINPUT_MOUSE_ABS;
    if (in.flags & ~NVINPUT_MF_RAW) return refuse("mouse: unknown flags", ERROR_INVALID_PARAMETER);
    if (abs ? (in.x < 0 || in.x > 65535 || in.y < 0 || in.y > 65535)
            : (in.x < -4096 || in.x > 4096 || in.y < -4096 || in.y > 4096))
        return refuse("mouse: x or y out of range", ERROR_INVALID_PARAMETER);
    if (in.flags & NVINPUT_MF_RAW) {
        if (in.buttons > 0xFFu) return refuse("mouse: raw AL above ff", ERROR_INVALID_PARAMETER);
        al = in.buttons;
    } else {
        if (in.buttons & ~(NVINPUT_BTN_LEFT | NVINPUT_BTN_RIGHT | NVINPUT_BTN_MIDDLE))
            return refuse("mouse: unknown buttons", ERROR_INVALID_PARAMETER);
        al = ((in.buttons & NVINPUT_BTN_LEFT) ? VMD_B1 : 0) | ((in.buttons & NVINPUT_BTN_RIGHT) ? VMD_B2 : 0) |
             ((in.buttons & NVINPUT_BTN_MIDDLE) ? VMD_B3 : 0);
    }
    if (!(have & (abs ? NVINPUT_HAVE_ABS : NVINPUT_HAVE_MOUSE)))
        return refuse(abs ? "mouse: VMD_Post_Absolute_Pointer_Message was not found at load"
                          : "mouse: VMD_Post_Pointer_Message was not found at load", ERROR_NOT_SUPPORTED);
    calls++;
    lbegin();
    ls("#");
    lu(calls);
    ls(abs ? " VMD_Post_Absolute_Pointer_Message" : " VMD_Post_Pointer_Message");
    ls(" ESI=");
    ld(in.x);
    ls(" EDI=");
    ld(in.y);
    ls(" AL=");
    lx(al, 2);
    ls(" EDX=");
    lx((u32)mouse_inst, 8);
    lend(NV_FALSE);
    cf = abs ? svc_post_abs(in.x, in.y, al, (u32)mouse_inst, sys_vm)
             : svc_post_rel(in.x, in.y, al, (u32)mouse_inst, sys_vm);
    lbegin();
    ls("#");
    lu(calls);
    ls(abs ? " VMD_Post_Absolute_Pointer_Message " : " VMD_Post_Pointer_Message ");
    ld(in.x);
    lc(',');
    ld(in.y);
    ls(" AL ");
    lx(al, 2);
    ls(" -> CF ");
    lu(cf);
    lend(NV_TRUE);
    out.carry = cf;
    out.left = 0;
    out.al = al;
    out.seq = calls;
    return reply(p, &out, sizeof out);
}

/* the ring's lines into the caller's buffer, 256 bytes at a time through
 * the stack (interrupts off only around the ring, never across a write to
 * the caller's pages, which may be paged out) */
static u32 do_log(const struct dioc_params *p)
{
    char chunk[256];
    u32 done = 0, k, i, f;
    if (!user_buf(p->out_buf, p->out_size ? p->out_size : 1)) return ERROR_INSUFFICIENT_BUFFER;
    while (done < p->out_size) {
        f = cpu_save_flags_cli();
        k = log_len;
        if (k > sizeof chunk) k = sizeof chunk;
        if (k > p->out_size - done) k = p->out_size - done;
        for (i = 0; i < k; i++) chunk[i] = log_buf[i];
        for (i = k; i < log_len; i++) log_buf[i - k] = log_buf[i];
        log_len -= k;
        cpu_restore_flags(f);
        if (!k) break;
        copy((char *)p->out_buf + done, chunk, k);
        done += k;
    }
    if (p->bytes_returned) *(u32 *)p->bytes_returned = done;
    return 0;
}

static u32 nvi_ioctl(const struct dioc_params *p)
{
    struct nvinput_info info;
    switch (p->io_control_code) {
    case DIOC_OPEN:
    case DIOC_CLOSEHANDLE:
        return 0;
    case NVINPUT_IOCTL_INFO:
        info.version = NVINPUT_VERSION;
        info.size = sizeof info;
        info.flags = have;
        info.vkd_version = vkd_ver;
        info.vmd_version = vmd_ver;
        info.vkd_services = vkd_svcs;
        info.vmd_services = vmd_svcs;
        info.calls = calls;
        info.log_lost = log_lost;
        info.sys_vm = sys_vm;
        return reply(p, &info, sizeof info);
    case NVINPUT_IOCTL_KEYS:
        return do_keys(p);
    case NVINPUT_IOCTL_MOUSE:
        return do_mouse(p);
    case NVINPUT_IOCTL_LOG:
        return do_log(p);
    default:
        lbegin();
        ls("refused: unknown ioctl ");
        lx(p->io_control_code, 8);
        lend(NV_TRUE);
        return ERROR_INVALID_FUNCTION;
    }
}

u32 __cdecl nvinput_control(u32 msg, u32 vm, u32 ecx, u32 edx, u32 esi, u32 edi)
{
    (void)vm; (void)ecx; (void)edx; (void)edi;
    switch (msg) {
    case DEVICE_INIT:
    case SYS_DYNAMIC_DEVICE_INIT:
        if (!probed) probe(msg);
        return 0;
    case SYS_DYNAMIC_DEVICE_EXIT:
        lbegin();
        ls("unloading after ");
        lu(calls);
        ls(" service call(s)");
        lend(NV_TRUE);
        return 0;
    case W32_DEVICEIOCONTROL:
        return nvi_ioctl((const struct dioc_params *)esi);
    default:
        return 0;
    }
}

/* Register interface -> __cdecl, then carry = (result != 0); as
 * vxd/main.c's vxd_control. */
__declspec(naked) static void nvi_control(void)
{
    _asm {
        push    ecx
        push    edx
        push    edi
        push    esi
        push    edx
        push    ecx
        push    ebx
        push    eax
        call    nvinput_control
        add     esp, 24
        pop     edx
        pop     ecx
        cmp     eax, 1
        cmc
        ret
    }
}
