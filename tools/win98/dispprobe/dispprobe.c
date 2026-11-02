/*
 * dispprobe.c - where does the display start live on this card in VBE
 * modes, and how does vertical blank look (hal32/README.md H3; rule 5:
 * diff first, write second).
 *
 * Lets the VBE BIOS move the display start (nv50.drv's private escape
 * 0x4E39 = VBE 4F07) and diffs the display engine's registers
 * (0x610000-0x61ffff, read through nv50core.vxd's read-only REG_PEEK)
 * before and after: registers that change between two snapshots without a
 * move are left out as volatile. Then samples the head's scanline counter
 * (0x616340 + head * 0x800, nouveau nv50_head_rgpos), the head timing
 * registers (0x610ae8.. + head * 0x540, nv50_head_state), VGA input status
 * (port 0x3DA) and times 4F07 with BL=0x80 (set during vertical retrace).
 *
 * The screen jumps down by 64 and 128 lines for a moment. Output: port
 * 0xE9 (~/win98/debugcon.log).
 */
#include <windows.h>
#include "nv50core/api.h"

#define NV50_ESC_DISPSTART 0x4E39
/* ranges searched: the display engine, and the legacy CRTC block */
static const DWORD ranges[3][2] = { { 0x610000u, 0x4000u }, { 0x600000u, 0x4000u }, { 0x640000u, 0x4000u } };
#define COUNT 0xC000u

static HANDLE dev;
static DWORD snap[5][COUNT];

static DWORD reg_of(DWORD i)
{
    int r;
    for (r = 0; r < 3; r++) {
        if (i < ranges[r][1]) return ranges[r][0] + i * 4;
        i -= ranges[r][1];
    }
    return 0;
}

static void e9(const char *s)
{
    while (*s) {
        __asm__ volatile("outb %b0, $0xe9" : : "a"(*s));
        s++;
    }
}

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    e9("dispprobe: ");
    e9(buf);
    e9("\r\n");
}

static DWORD peek(DWORD off)
{
    struct nv50_reg_in in;
    struct nv50_reg_out out;
    DWORD got;
    in.offset = off;
    in.value = 0;
    out.value = 0xDEADDEAD;
    DeviceIoControl(dev, NV50_IOCTL_REG_PEEK, &in, sizeof in, &out, sizeof out, &got, NULL);
    return out.value;
}

static void snapshot(DWORD *s)
{
    DWORD i;
    for (i = 0; i < COUNT; i++) s[i] = peek(reg_of(i));
}

static WORD dispstart(HDC dc, WORD bl, WORD x, WORD y, WORD *ox, WORD *oy)
{
    WORD in[3], out[3];
    in[0] = bl;
    in[1] = x;
    in[2] = y;
    out[0] = out[1] = out[2] = 0;
    ExtEscape(dc, NV50_ESC_DISPSTART, sizeof in, (LPCSTR)in, sizeof out, (LPSTR)out);
    if (ox) *ox = out[1];
    if (oy) *oy = out[2];
    return out[0];
}

static BYTE inb(WORD port)
{
    BYTE v;
    __asm__ volatile("inb %w1, %b0" : "=a"(v) : "d"(port));
    return v;
}

static void outb(WORD port, BYTE v)
{
    __asm__ volatile("outb %b0, %w1" : : "a"(v), "d"(port));
}

/* VGA CRTC registers CR00..CRFF through ports 0x3D4/0x3D5 (the index is
 * restored afterwards). */
static BYTE crtc[8][256];
static void crtc_snap(BYTE *c)
{
    BYTE idx = inb(0x3D4), lock;
    int i;
    outb(0x3D4, 0x1F);                  /* NVIDIA extended registers: unlock (0x57) */
    lock = inb(0x3D5);
    outb(0x3D5, 0x57);
    for (i = 0; i < 256; i++) {
        outb(0x3D4, (BYTE)i);
        c[i] = inb(0x3D5);
    }
    c[0x1F] = lock;
    outb(0x3D4, 0x1F);
    outb(0x3D5, lock == 0x03 ? 0x57 : 0x99);   /* reads 3 when unlocked, 0 or 1 locked (nouveau) */
    outb(0x3D4, idx);
}

void __stdcall start(void)
{
    struct nv50_info info;
    HDC dc = GetDC(NULL);
    DWORD got, i, h, n_vol = 0, n_diff = 0;
    WORD x0 = 0, y0 = 0, ax;
    LARGE_INTEGER f, t0, t1;

    dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    ZeroMemory(&info, sizeof info);
    if (dev == INVALID_HANDLE_VALUE ||
        !DeviceIoControl(dev, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) ||
        info.api_version != NV50CORE_API_VERSION) {
        say("no nv50core.vxd");
        ExitProcess(1);
    }
    ax = dispstart(dc, 0x01, 0, 0, &x0, &y0);
    if (lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "write") == 0) {
        /* SCANOUT_BASE through the VxD, read back over time */
        static const DWORD offs[6] = { 0x130000, 0x000000, 0x050000, 0x137000, 0x4c000 * 4, 0x0 };
        struct nv50_scanout_base_in bi;
        struct nv50_scanout_status_out st;
        DWORD k, rep, t0, got2;
        dispstart(dc, 0x00, 0, 100, NULL, NULL);        /* the BIOS moves it once first */
        DeviceIoControl(dev, NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &st, sizeof st, &got2, NULL);
        say("write: after 4F07 0,100: start %lx (want %lx)", st.base, 100ul * info.fb_pitch);
        for (rep = 0; rep < 20; rep++) {
            DWORD reads[4], lines[4];
            k = rep % 6;
            bi.vram_offset = offs[k] + (rep / 6) * 0x1000;
            bi.wait_vblank = 0;
            DeviceIoControl(dev, NV50_IOCTL_SCANOUT_BASE, &bi, sizeof bi, NULL, 0, &got2, NULL);
            t0 = GetTickCount();
            DeviceIoControl(dev, NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &st, sizeof st, &got2, NULL);
            reads[0] = st.base; lines[0] = st.line;
            while (GetTickCount() - t0 < 1) ;
            DeviceIoControl(dev, NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &st, sizeof st, &got2, NULL);
            reads[1] = st.base; lines[1] = st.line;
            Sleep(20);
            DeviceIoControl(dev, NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &st, sizeof st, &got2, NULL);
            reads[2] = st.base; lines[2] = st.line;
            Sleep(20);
            DeviceIoControl(dev, NV50_IOCTL_SCANOUT_STATUS, NULL, 0, &st, sizeof st, &got2, NULL);
            reads[3] = st.base; lines[3] = st.line;
            say("write %lu: %lx -> reads %lx (line %lu), %lx (%lu), %lx (%lu), %lx (%lu)%s", rep, bi.vram_offset,
                reads[0], lines[0], reads[1], lines[1], reads[2], lines[2], reads[3], lines[3],
                (reads[0] == bi.vram_offset && reads[3] == bi.vram_offset) ? "" : "  <-- differs");
        }
        bi.vram_offset = 0;
        DeviceIoControl(dev, NV50_IOCTL_SCANOUT_BASE, &bi, sizeof bi, NULL, 0, &got2, NULL);
        dispstart(dc, 0x00, x0, y0, NULL, NULL);
        say("done");
        ExitProcess(0);
    }
    {
        /* enc8 / enc16: the same at 640x480 in that depth (the start
         * address unit may depend on the mode) */
        const char *cl = GetCommandLineA() + lstrlenA(GetCommandLineA());
        DWORD depth = lstrcmpiA(cl - 4, "enc8") == 0 ? 8 : lstrcmpiA(cl - 5, "enc16") == 0 ? 16 : 0;
        if (depth) {
            DEVMODEA dm;
            static const WORD xs[10] = { 0, 0, 0, 0, 0, 7, 0, 0, 0, 0 }, ys[10] = { 0, 1, 3, 64, 65, 0, 410, 512, 819, 1600 };
            int k;
            ZeroMemory(&dm, sizeof dm);
            dm.dmSize = sizeof dm;
            dm.dmPelsWidth = 640;
            dm.dmPelsHeight = 480;
            dm.dmBitsPerPel = depth;
            dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
            say("enc%lu: ChangeDisplaySettings %ld", depth, ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN));
            Sleep(1500);
            ReleaseDC(NULL, dc);
            dc = GetDC(NULL);
            for (k = 0; k < 10; k++) {
                DWORD c, e;
                WORD ax = dispstart(dc, 0x00, xs[k], ys[k], NULL, NULL);
                c = peek(0x61940c);
                e = peek(0x619434);
                say("enc%lu: 4F07 %04x x %u y %u (%lx bytes at pitch %lu): CR0C %02lx CR0D %02lx CR35 %02lx -> %lx units", depth, ax, xs[k],
                    ys[k], (DWORD)ys[k] * 640 * (depth / 8) + xs[k] * (depth / 8), 640 * (depth / 8), c & 0xff,
                    c >> 8 & 0xff, e >> 8 & 0xff, (e >> 8 & 0xff) << 16 | (c & 0xff) << 8 | (c >> 8 & 0xff));
            }
            dispstart(dc, 0x00, 0, 0, NULL, NULL);
            ChangeDisplaySettingsA(NULL, 0);
            say("done");
            ExitProcess(0);
        }
    }
    if (lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 3, "enc") == 0) {
        /* the start address encoding: CR0C/CR0D and 0x619400-0x6194fc */
        static const WORD xs[7] = { 0, 0, 0, 0, 0, 0, 7 }, ys[7] = { 0, 1, 3, 64, 65, 767, 0 };
        static DWORD r6[7][64];
        static BYTE c0c[7], c0d[7];
        int k, j;
        for (k = 0; k < 7; k++) {
            BYTE idx;
            dispstart(dc, 0x00, xs[k], ys[k], NULL, NULL);
            idx = inb(0x3D4);
            outb(0x3D4, 0x0C);
            c0c[k] = inb(0x3D5);
            outb(0x3D4, 0x0D);
            c0d[k] = inb(0x3D5);
            outb(0x3D4, idx);
            for (j = 0; j < 64; j++) r6[k][j] = peek(0x619400 + j * 4);
        }
        dispstart(dc, 0x00, x0, y0, NULL, NULL);
        for (k = 0; k < 7; k++)
            say("enc: x %u y %u (%lu bytes): CR0C %02x CR0D %02x  619434 %08lx", xs[k], ys[k],
                (DWORD)ys[k] * 4096 + xs[k] * 4, c0c[k], c0d[k], r6[k][0x34 / 4]);
        for (j = 0; j < 64; j++) {
            BOOL ch = FALSE;
            for (k = 1; k < 7; k++)
                if (r6[k][j] != r6[0][j]) ch = TRUE;
            if (ch)
                say("enc: %06lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx", 0x619400ul + j * 4, r6[0][j], r6[1][j],
                    r6[2][j], r6[3][j], r6[4][j], r6[5][j], r6[6][j]);
        }
        say("done");
        ExitProcess(0);
    }
    if (lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "show") == 0) {
        /* for the camera: the display start 384 rows down for 6 s */
        ax = dispstart(dc, 0x00, 0, 384, NULL, NULL);
        say("show: start 0,384 (ax %x) for 6 s", ax);
        Sleep(6000);
        dispstart(dc, 0x00, x0, y0, NULL, NULL);
        say("done");
        ExitProcess(0);
    }
    say("4F07 get: ax %x, start %u,%u; screen %ux%u; pitch from GET_INFO %lu", ax, x0, y0,
        GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), (DWORD)info.fb_pitch);

    {
        /* where the start address goes: rows with nonzero low bits too */
        static const WORD rows[5] = { 0, 1, 3, 64, 65 };
        int r;
        for (r = 0; r < 5; r++) {
            dispstart(dc, 0x00, 0, rows[r], NULL, NULL);
            crtc_snap(crtc[r + 3]);
        }
        dispstart(dc, 0x00, x0, y0, NULL, NULL);
        for (i = 0; i < 256; i++) {
            BOOL ch = FALSE;
            for (r = 1; r < 5; r++)
                if (crtc[r + 3][i] != crtc[3][i]) ch = TRUE;
            if (ch)
                say("  CR%02lx (unlocked) at rows 0/1/3/64/65: %02x %02x %02x %02x %02x", i, crtc[3][i], crtc[4][i],
                    crtc[5][i], crtc[6][i], crtc[7][i]);
        }
        say("  CR1F lock value found: %02x", crtc[3][0x1F]);
    }
    crtc_snap(crtc[0]);
    snapshot(snap[0]);
    snapshot(snap[1]);
    ax = dispstart(dc, 0x00, 0, 64, NULL, NULL);
    crtc_snap(crtc[1]);
    snapshot(snap[2]);
    dispstart(dc, 0x00, 0, 128, NULL, NULL);
    crtc_snap(crtc[2]);
    snapshot(snap[3]);
    dispstart(dc, 0x00, 7, 0, NULL, NULL);        /* x moves too: 7 pixels */
    crtc_snap(crtc[3]);
    dispstart(dc, 0x00, x0, y0, NULL, NULL);
    snapshot(snap[4]);
    for (i = 0; i < 256; i++)
        if (crtc[0][i] != crtc[1][i] || crtc[1][i] != crtc[2][i] || crtc[0][i] != crtc[3][i])
            say("  CR%02lx: start 0: %02x, row 64: %02x, row 128: %02x, x 7: %02x", i, crtc[0][i], crtc[1][i],
                crtc[2][i], crtc[3][i]);
    {
        char line[200];
        int k, o = 0;
        for (k = 0; k < 64; k++) o += wsprintfA(line + o, "%02x", crtc[0][k]);
        say("  CR00-3F at start 0: %s", line);
    }
    say("4F07 set 0,64: ax %x", ax);
    {
        DWORD run0 = 0, inrun = 0, n_off = 0;
        for (i = 0; i <= COUNT; i++) {
            BOOL ch = i < COUNT && snap[0][i] == snap[1][i] && (snap[0][i] != snap[2][i] || snap[2][i] != snap[3][i]);
            if (i < COUNT && snap[0][i] != snap[1][i]) n_vol++;
            if (ch) {
                n_diff++;
                if (!inrun) { inrun = 1; run0 = i; }
            } else if (inrun) {
                inrun = 0;
                if ((snap[0][run0] & 0xFFFFFF00u) != 0xFFFFFF00u && snap[0][run0] != 4)
                    say("  changed: %06lx-%06lx (%lu registers), first %08lx -> %08lx", reg_of(run0), reg_of(i - 1),
                        i - run0, snap[0][run0], snap[2][run0]);
            }
            /* offset-dependent: different at start rows 64 and 128 (not the
             * 0xffffff04 / 0x00000004 values unclaimed addresses return) */
            if (i < COUNT && snap[0][i] == snap[1][i] && snap[2][i] != snap[3][i] &&
                (snap[2][i] & 0xFFFFFF00u) != 0xFFFFFF00u && (snap[3][i] & 0xFFFFFF00u) != 0xFFFFFF00u && n_off++ < 40)
                say("  OFFSET? %06lx: start 0: %08lx, 64: %08lx, 128: %08lx, back: %08lx", reg_of(i), snap[0][i],
                    snap[2][i], snap[3][i], snap[4][i]);
        }
        say("%lu registers changed with the display start (%lu with the offset), %lu volatile left out", n_diff,
            n_off, n_vol);
    }

    for (h = 0; h < 2; h++) {
        DWORD o = h * 0x540, mn = 0xFFFFFFFF, mx = 0, v, wraps = 0, last = 0;
        say("head %lu: 610ad0 %08lx  610ae8 %08lx/%08lx  610af0 %08lx/%08lx  610af8 %08lx/%08lx  610b00 %08lx/%08lx", h,
            peek(0x610ad0 + o), peek(0x610ae8 + o), peek(0x610aec + o), peek(0x610af0 + o), peek(0x610af4 + o),
            peek(0x610af8 + o), peek(0x610afc + o), peek(0x610b00 + o), peek(0x610b04 + o));
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        for (i = 0; i < 20000; i++) {
            v = peek(0x616340 + h * 0x800) & 0xFFFF;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            if (v + 100 < last) wraps++;
            last = v;
        }
        QueryPerformanceCounter(&t1);
        say("head %lu scanline 616340: min %lu max %lu, %lu wraps in %lu ms", h, mn, mx, wraps,
            (DWORD)((t1.QuadPart - t0.QuadPart) * 1000 / f.QuadPart));
    }
    {
        DWORD set = 0;
        for (i = 0; i < 20000; i++)
            if (inb(0x3DA) & 8) set++;
        say("VGA 3DA bit 3 (vertical retrace) set in %lu of 20000 reads", set);
    }
    QueryPerformanceCounter(&t0);
    for (i = 0; i < 10; i++) dispstart(dc, 0x80, x0, y0, NULL, NULL);
    QueryPerformanceCounter(&t1);
    say("10 x 4F07 BL=80 (set in vertical retrace): %lu us", (DWORD)((t1.QuadPart - t0.QuadPart) * 1000000 / f.QuadPart));
    ReleaseDC(NULL, dc);
    say("done");
    ExitProcess(0);
}
