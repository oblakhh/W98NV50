/* SPDX-License-Identifier: MIT */
/*
 * ddtest.c - checks of nv50hal.dll, the DirectDraw HAL (hal32/README.md).
 *
 *   ddtest          everything below
 *   ddtest desktop  H0 + H1 in the current desktop mode only
 *   ddtest gdi16    on a 16-bit desktop: only GDI's readback calibration
 *                   (gdi16_calibrate below; H0 runs it too)
 *
 * H0 (primary): DirectDrawCreate, the driver's and the emulation's (HEL)
 *   caps, a pattern written into the primary through Lock and read back
 *   with GDI.
 * H1 (surfaces): offscreen surfaces in video memory at 8/16/32 bpp are
 *   created, written through Lock and read back through Lock byte for
 *   byte; 64 surfaces allocated and released with GetAvailableVidMem
 *   checked for leaks; one 16 MB surface; a surface blitted to the primary
 *   (by DirectDraw's emulation until H2) and read back with GDI.
 * H2 (bltcheck): every Blt case runs on video-memory surfaces (the HAL,
 *   on the GPU) and on system-memory copies (DirectDraw's emulation, the
 *   reference), and the results are compared byte for byte: colour fills,
 *   copies, overlapping copies in four directions, clipped blits, the
 *   primary as destination and as source; plus fill/copy timings.
 * H3 (flip): in each exclusive mode a flip chain (front + 1 back buffer,
 *   + 2 at 32 bpp): after every Flip the display's start, read from
 *   nv50core.vxd (SCANOUT_STATUS), must be the memory DirectDraw now calls
 *   the front buffer; flips per second with DDFLIP_WAIT (vsync), vertical
 *   blank waits, GetScanLine; after the chain is gone the display shows
 *   GDI's screen (offset 0) again.
 * Modes: exclusive full screen, SetDisplayMode 640x480 at 8/16/32 bpp (the
 *   hand-off's DDCREATEDRIVEROBJECT again), in each the primary and an
 *   offscreen surface written, blitted and compared through Lock, and the
 *   bltcheck. The flip checks run under vsync "application" and frame
 *   limit 1/1, whatever the settings were (put back at the end).
 * Reclaim (also alone as "ddtest reclaim"): a child ddtest that leaves
 *   without releasing its surfaces and textures, by ExitProcess and by
 *   TerminateProcess; video memory and the VxD's buffers come back
 *   (test_reclaim below).
 * Many (also alone as "ddtest many", "ddtest many full"): 5000 surfaces
 *   at once, as the levels of 1000 textures (test_many below).
 * Exclkill (alone as "ddtest exclkill", not in the suite): a full-screen
 *   child killed with its flip chain on display, then a second start;
 *   what the display, the mode and the second start show (test_exclkill
 *   below).
 * Background (alone as "ddtest background", not in the suite): a windowed
 *   program goes on while the tester runs a full-screen DOS program
 *   (test_background below).
 * T3 (vsync, also alone as "ddtest vsync"): the flip rate at 640x480x16
 *   for each vsync / frame-limit setting (set through the VxD) and
 *   DDFLIP_NOVSYNC / DDFLIP_INTERVALn, against the refresh on the line
 *   counter (test_vsync below), and Blts that show a frame (also alone as
 *   "ddtest vsyncblt": test_vsync_blt below).
 *
 * Every check prints one "ddtest: ..." line where the driver logs
 * (common/tlog.h: port 0xE9 in the VM, $VM_DIR/debugcon.log; the VxD's
 * ring on a PC, NVLOG.EXE); failures contain "FAIL". The last line counts
 * them. Nothing on disk.
 */
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include "nv50core/api.h"
#include "../common/tlog.h"

static DWORD measure_frame_us(void);   /* the display's frame from SCANOUT_STATUS (below) */

static int fails;

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    tlog_say("ddtest: ", buf);
}

static void check(BOOL ok, const char *what, HRESULT hr)
{
    if (!ok) fails++;
    say("%s %s (%08lx)", ok ? "ok  " : "FAIL", what, hr);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return DefWindowProcA(h, m, wp, lp);
}

/* Let the window and the desktop finish what a mode change makes them
 * paint, as a full-screen program's message loop does. */
static void settle(HWND wnd, BOOL cover)
{
    MSG msg;
    DWORD t0 = GetTickCount();
    if (cover)
        SetWindowPos(wnd, HWND_TOPMOST, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                     SWP_SHOWWINDOW);
    while (GetTickCount() - t0 < 500) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(10);
    }
}

/* The pattern pixel at (x, y) for 16/32 bpp, and as a COLORREF. */
static DWORD pattern(int x, int y, DWORD bpp, COLORREF *rgb)
{
    BYTE r = (BYTE)(x * 8), g = (BYTE)(y * 8), b = (BYTE)((x ^ y) * 16);
    if (bpp == 32) {
        *rgb = RGB(r, g, b);
        return (DWORD)r << 16 | (DWORD)g << 8 | b;
    }
    r &= 0xF8; g &= 0xFC; b &= 0xF8;
    *rgb = RGB(r, g, b);
    return (DWORD)(r >> 3) << 11 | (DWORD)(g >> 2) << 5 | (b >> 3);
}

static BYTE byte_at(DWORD x, DWORD y, DWORD seed)
{
    return (BYTE)(x * 7 + y * 13 + seed);
}

static void pixfmt(DDPIXELFORMAT *pf, DWORD bpp)
{
    ZeroMemory(pf, sizeof *pf);
    pf->dwSize = sizeof *pf;
    pf->dwFlags = DDPF_RGB | (bpp == 8 ? DDPF_PALETTEINDEXED8 : 0);
    pf->dwRGBBitCount = bpp;
    if (bpp == 16) { pf->dwRBitMask = 0xF800; pf->dwGBitMask = 0x07E0; pf->dwBBitMask = 0x001F; }
    if (bpp == 32) { pf->dwRBitMask = 0xFF0000; pf->dwGBitMask = 0xFF00; pf->dwBBitMask = 0xFF; }
}

/* An offscreen surface in video memory; bpp 0 = the primary's format. */
static HRESULT make_surface(LPDIRECTDRAW dd, DWORD w, DWORD h, DWORD bpp, LPDIRECTDRAWSURFACE *out)
{
    DDSURFACEDESC sd;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | (bpp ? DDSD_PIXELFORMAT : 0);
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    sd.dwWidth = w;
    sd.dwHeight = h;
    if (bpp) pixfmt(&sd.ddpfPixelFormat, bpp);
    *out = NULL;
    return IDirectDraw_CreateSurface(dd, &sd, out, NULL);
}

/* Fill the surface's bytes with byte_at(), or compare them; returns the
 * number of wrong bytes (compare) and the lock's description in *sd. */
static DWORD bytes(LPDIRECTDRAWSURFACE s, DWORD seed, BOOL write, DDSURFACEDESC *sd, HRESULT *hr)
{
    DWORD x, y, row, bad = 0;
    ZeroMemory(sd, sizeof *sd);
    sd->dwSize = sizeof *sd;
    *hr = IDirectDrawSurface_Lock(s, NULL, sd, DDLOCK_WAIT | (write ? DDLOCK_WRITEONLY : DDLOCK_READONLY), NULL);
    if (FAILED(*hr)) return 0xFFFFFFFF;
    row = sd->dwWidth * (sd->ddpfPixelFormat.dwRGBBitCount / 8);
    for (y = 0; y < sd->dwHeight; y++) {
        BYTE *p = (BYTE *)sd->lpSurface + y * sd->lPitch;
        for (x = 0; x < row; x++) {
            if (write) p[x] = byte_at(x, y, seed);
            else if (p[x] != byte_at(x, y, seed)) bad++;
        }
    }
    IDirectDrawSurface_Unlock(s, NULL);
    return bad;
}

/* ------------------------------------------------------------- bltcheck */

static DWORD rnd_state = 12345;
static DWORD rnd(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return rnd_state >> 8;
}

static HRESULT make_plain(LPDIRECTDRAW dd, DWORD w, DWORD h, BOOL sysmem, LPDIRECTDRAWSURFACE *out)
{
    DDSURFACEDESC sd;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | (sysmem ? DDSCAPS_SYSTEMMEMORY : DDSCAPS_VIDEOMEMORY);
    sd.dwWidth = w;
    sd.dwHeight = h;
    *out = NULL;
    return IDirectDraw_CreateSurface(dd, &sd, out, NULL);
}

/* Bytes that differ between two surfaces of the same size and format;
 * *at = the first one as y << 16 | x (in bytes). */
static DWORD compare(LPDIRECTDRAWSURFACE a, LPDIRECTDRAWSURFACE b, DWORD *at)
{
    DDSURFACEDESC da, db;
    DWORD x, y, row, bad = 0;
    ZeroMemory(&da, sizeof da);
    ZeroMemory(&db, sizeof db);
    da.dwSize = db.dwSize = sizeof da;
    *at = 0;
    if (FAILED(IDirectDrawSurface_Lock(a, NULL, &da, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return 0xFFFFFFFF;
    if (FAILED(IDirectDrawSurface_Lock(b, NULL, &db, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        IDirectDrawSurface_Unlock(a, NULL);
        return 0xFFFFFFFF;
    }
    row = da.dwWidth * (da.ddpfPixelFormat.dwRGBBitCount / 8);
    for (y = 0; y < da.dwHeight; y++) {
        const BYTE *pa = (const BYTE *)da.lpSurface + y * da.lPitch;
        const BYTE *pb = (const BYTE *)db.lpSurface + y * db.lPitch;
        for (x = 0; x < row; x++)
            if (pa[x] != pb[x]) {
                if (!bad) *at = y << 16 | x;
                bad++;
            }
    }
    IDirectDrawSurface_Unlock(b, NULL);
    IDirectDrawSurface_Unlock(a, NULL);
    return bad;
}

/* The same bytes into a surface pair. */
static void fill_pair(LPDIRECTDRAWSURFACE v, LPDIRECTDRAWSURFACE s, DWORD seed)
{
    DDSURFACEDESC sd;
    HRESULT hr;
    bytes(v, seed, TRUE, &sd, &hr);
    bytes(s, seed, TRUE, &sd, &hr);
}

static void fx_fill(DDBLTFX *fx, DWORD color)
{
    ZeroMemory(fx, sizeof *fx);
    fx->dwSize = sizeof *fx;
    fx->dwFillColor = color;
}

/* One case on both pairs: (vd, vs) in video memory, (sd, ss) in system
 * memory; src NULL = colour fill. */
static void blt_case(const char *label, DWORD bpp, LPDIRECTDRAWSURFACE vd, LPDIRECTDRAWSURFACE vs,
                     LPDIRECTDRAWSURFACE sd, LPDIRECTDRAWSURFACE ss, const RECT *dr, const RECT *sr, BOOL fill)
{
    DDBLTFX fx;
    HRESULT h1, h2;
    DWORD bad, at;
    char what[200];
    DWORD color = rnd() ^ rnd() << 8;
    fx_fill(&fx, bpp == 8 ? color & 0xFF : bpp == 16 ? color & 0xFFFF : color);
    if (fill) {
        h1 = IDirectDrawSurface_Blt(vd, (LPRECT)dr, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        h2 = IDirectDrawSurface_Blt(sd, (LPRECT)dr, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    } else {
        h1 = IDirectDrawSurface_Blt(vd, (LPRECT)dr, vs, (LPRECT)sr, DDBLT_WAIT, NULL);
        h2 = IDirectDrawSurface_Blt(sd, (LPRECT)dr, ss, (LPRECT)sr, DDBLT_WAIT, NULL);
    }
    bad = compare(vd, sd, &at);
    wsprintfA(what, "bltcheck %lu bpp %s: video %08lx, system %08lx, %lu bytes differ (first at %lu,%lu)", bpp, label,
              h1, h2, bad, at & 0xFFFF, at >> 16);
    check(h1 == h2 && bad == 0, what, h1);
}

static void test_stretch(LPDIRECTDRAW dd, LPDIRECTDRAWSURFACE va, LPDIRECTDRAWSURFACE vb, LPDIRECTDRAWSURFACE sa,
                         LPDIRECTDRAWSURFACE sb, DWORD bpp);
static void test_colorkey(LPDIRECTDRAWSURFACE va, LPDIRECTDRAWSURFACE vb, LPDIRECTDRAWSURFACE sa,
                          LPDIRECTDRAWSURFACE sb, DWORD bpp);

static void test_bltcheck(LPDIRECTDRAW dd)
{
    static const RECT fills[5] = { { 0, 0, 256, 256 }, { 10, 20, 11, 21 }, { 5, 7, 250, 9 }, { 100, 100, 200, 256 },
                                   { 255, 0, 256, 256 } };
    static const RECT copies[5][2] = {
        { { 10, 10, 74, 74 }, { 0, 0, 64, 64 } },       { { 0, 0, 64, 64 }, { 192, 192, 256, 256 } },
        { { 0, 0, 256, 256 }, { 0, 0, 256, 256 } },     { { 37, 41, 38, 42 }, { 200, 3, 201, 4 } },
        { { 0, 5, 256, 6 }, { 0, 100, 256, 101 } } };
    static const RECT overlaps[4][2] = {
        { { 10, 10, 210, 210 }, { 0, 0, 200, 200 } },   { { 0, 0, 200, 200 }, { 10, 10, 210, 210 } },
        { { 0, 64, 256, 192 }, { 0, 0, 256, 128 } },    { { 0, 0, 206, 256 }, { 50, 0, 256, 256 } } };
    LPDIRECTDRAWSURFACE va = NULL, vb = NULL, sa = NULL, sb = NULL;
    LPDIRECTDRAWCLIPPER clip = NULL;
    DDSURFACEDESC desc;
    HRESULT hr;
    DWORD bpp, t0, t_v, t_s;
    int i;
    char label[64], what[200];

    if (FAILED(hr = make_plain(dd, 256, 256, FALSE, &va)) || FAILED(hr = make_plain(dd, 256, 256, FALSE, &vb)) ||
        FAILED(hr = make_plain(dd, 256, 256, TRUE, &sa)) || FAILED(hr = make_plain(dd, 256, 256, TRUE, &sb))) {
        check(FALSE, "bltcheck: surfaces", hr);
        goto out;
    }
    ZeroMemory(&desc, sizeof desc);
    desc.dwSize = sizeof desc;
    IDirectDrawSurface_GetSurfaceDesc(va, &desc);
    bpp = desc.ddpfPixelFormat.dwRGBBitCount;
    fill_pair(va, sa, 1);
    fill_pair(vb, sb, 2);

    for (i = 0; i < 5; i++) {
        wsprintfA(label, "fill %ld,%ld-%ld,%ld", fills[i].left, fills[i].top, fills[i].right, fills[i].bottom);
        blt_case(label, bpp, vb, NULL, sb, NULL, &fills[i], NULL, TRUE);
    }
    fill_pair(vb, sb, 3);
    for (i = 0; i < 5; i++) {
        wsprintfA(label, "copy %ld,%ld -> %ld,%ld (%ldx%ld)", copies[i][1].left, copies[i][1].top,
                  copies[i][0].left, copies[i][0].top, copies[i][0].right - copies[i][0].left,
                  copies[i][0].bottom - copies[i][0].top);
        blt_case(label, bpp, vb, va, sb, sa, &copies[i][0], &copies[i][1], FALSE);
    }
    for (i = 0; i < 4; i++) {
        fill_pair(vb, sb, 10 + i);
        wsprintfA(label, "overlap %ld,%ld -> %ld,%ld", overlaps[i][1].left, overlaps[i][1].top,
                  overlaps[i][0].left, overlaps[i][0].top);
        blt_case(label, bpp, vb, vb, sb, sb, &overlaps[i][0], &overlaps[i][1], FALSE);
    }
    /* system memory onto video memory (DDCAPS_CANBLTSYSMEM: the HAL's CPU
     * copy; a declined one came back as DDERR_UNSUPPORTED, 2026-11-03) */
    fill_pair(vb, sb, 4);
    for (i = 0; i < 5; i++) {
        wsprintfA(label, "sysmem copy %ld,%ld -> %ld,%ld (%ldx%ld)", copies[i][1].left, copies[i][1].top,
                  copies[i][0].left, copies[i][0].top, copies[i][0].right - copies[i][0].left,
                  copies[i][0].bottom - copies[i][0].top);
        blt_case(label, bpp, vb, sa, sb, sa, &copies[i][0], &copies[i][1], FALSE);
    }

    /* clipped: two rectangles of a clip list on both destinations */
    if (SUCCEEDED(IDirectDraw_CreateClipper(dd, 0, &clip, NULL))) {
        struct { RGNDATAHEADER h; RECT r[2]; } rgn;
        ZeroMemory(&rgn, sizeof rgn);
        rgn.h.dwSize = sizeof rgn.h;
        rgn.h.iType = RDH_RECTANGLES;
        rgn.h.nCount = 2;
        rgn.h.nRgnSize = sizeof rgn.r;
        SetRect(&rgn.h.rcBound, 0, 0, 256, 256);
        SetRect(&rgn.r[0], 0, 0, 100, 256);
        SetRect(&rgn.r[1], 150, 30, 256, 200);
        hr = IDirectDrawClipper_SetClipList(clip, (LPRGNDATA)&rgn, 0);
        fill_pair(vb, sb, 20);
        if (SUCCEEDED(hr) && SUCCEEDED(IDirectDrawSurface_SetClipper(vb, clip)) &&
            SUCCEEDED(IDirectDrawSurface_SetClipper(sb, clip))) {
            blt_case("clipped fill", bpp, vb, NULL, sb, NULL, &fills[0], NULL, TRUE);
            blt_case("clipped copy", bpp, vb, va, sb, sa, &copies[2][0], &copies[2][1], FALSE);
            fill_pair(vb, sb, 21);
            blt_case("clipped sysmem copy", bpp, vb, sa, sb, sa, &copies[2][0], &copies[2][1], FALSE);
            IDirectDrawSurface_SetClipper(vb, NULL);
            IDirectDrawSurface_SetClipper(sb, NULL);
        } else {
            check(FALSE, "bltcheck: clip list", hr);
        }
        IDirectDrawClipper_Release(clip);
    }

    test_colorkey(va, vb, sa, sb, bpp);
    test_stretch(dd, va, vb, sa, sb, bpp);

    /* timing: 200 fills and 200 copies of the whole surface */
    {
        DDBLTFX fx;
        RECT full = { 0, 0, 256, 256 };
        fx_fill(&fx, 0x5A);
        t0 = GetTickCount();
        for (i = 0; i < 200; i++) {
            IDirectDrawSurface_Blt(vb, &full, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
            IDirectDrawSurface_Blt(vb, &full, va, &full, DDBLT_WAIT, NULL);
        }
        compare(vb, vb, (DWORD *)&t_v);  /* waits for the GPU through Lock */
        t_v = GetTickCount() - t0;
        t0 = GetTickCount();
        for (i = 0; i < 200; i++) {
            IDirectDrawSurface_Blt(sb, &full, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
            IDirectDrawSurface_Blt(sb, &full, sa, &full, DDBLT_WAIT, NULL);
        }
        t_s = GetTickCount() - t0;
        wsprintfA(what, "bltcheck %lu bpp timing: 200 x (fill + copy) of 256x256: video memory %lu ms, system memory %lu ms",
                  bpp, t_v, t_s);
        say("%s", what);
    }
out:
    if (va) IDirectDrawSurface_Release(va);
    if (vb) IDirectDrawSurface_Release(vb);
    if (sa) IDirectDrawSurface_Release(sa);
    if (sb) IDirectDrawSurface_Release(sb);
}

/* Stretching. The source holds its own coordinates (x | y << 16, 32 bpp),
 * so each destination pixel tells which source pixel it came from. The
 * HAL reproduces DirectDraw's emulation exactly except where the
 * emulation is not one formula (small odd enlargements, clipped
 * stretches, which DirectDraw splits into rounded sub-blits; see
 * docs/history/hardware-2026-12-13.md 2026-11-02): every pixel must come from the
 * emulation's source pixel or a neighbour (+-1 per axis). */
static DWORD px_at(const DDSURFACEDESC *d, DWORD x, DWORD y);

/* Coordinates as a pixel: x | y << 16 at 32 bpp, x | y << 8 at 16 bpp
 * (surfaces of 256x256). marker: fill with this value instead. */
static void coord_fill(LPDIRECTDRAWSURFACE s, DWORD marker)
{
    DDSURFACEDESC sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) return;
    for (y = 0; y < sd.dwHeight; y++)
        for (x = 0; x < sd.dwWidth; x++) {
            BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch;
            if (sd.ddpfPixelFormat.dwRGBBitCount == 32) ((DWORD *)p)[x] = marker ? marker : x | y << 16;
            else ((WORD *)p)[x] = (WORD)(marker ? marker : (x & 0xFF) | (y & 0xFF) << 8);
        }
    IDirectDrawSurface_Unlock(s, NULL);
}

static void coords_of(DWORD v, DWORD bpp, LONG *x, LONG *y)
{
    if (bpp == 32) { *x = (LONG)(v & 0xFFFF); *y = (LONG)(v >> 16); }
    else { *x = (LONG)(v & 0xFF); *y = (LONG)(v >> 8); }
}

/* The source pixel nv50hal means destination pixel i of an axis to come
 * from (hal32/blt.c stretch_axis): floor((i*s + e0) / d), e0 = s - d/2
 * shrinking, s/2 enlarging. */
static LONG model_idx(LONG i, LONG s0, LONG s, LONG d)
{
    LONG e0 = s > d ? s - d / 2 : s / 2;
    return s0 + (LONG)(((__int64)i * s + e0) / d);
}

typedef struct {
    DWORD model_off, model_bad; /* GPU pixels one source pixel from where the HAL meant them, further */
    DWORD exact, near_, far_;   /* the GPU against the emulation */
} STRETCH_RESULT;

/* v: the GPU's result, s: the emulation's; dr/sr: the blit; clip: the
 * destination clip rectangles (n = 0: none). 32-bpp pixels compare
 * without the top byte (keyed blits write 0xFF there, hal32/blt.c). */
static void stretch_compare(LPDIRECTDRAWSURFACE v, LPDIRECTDRAWSURFACE s, const RECT *dr, const RECT *sr,
                            const RECT *clip, int n, STRETCH_RESULT *res)
{
    DDSURFACEDESC dv, ds;
    DWORD x, y, bpp, mask, marker, shown = 0;
    ZeroMemory(res, sizeof *res);
    ZeroMemory(&dv, sizeof dv);
    ZeroMemory(&ds, sizeof ds);
    dv.dwSize = ds.dwSize = sizeof dv;
    if (FAILED(IDirectDrawSurface_Lock(v, NULL, &dv, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        res->model_bad = 0xFFFFFFFF;
        return;
    }
    if (FAILED(IDirectDrawSurface_Lock(s, NULL, &ds, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        IDirectDrawSurface_Unlock(v, NULL);
        res->model_bad = 0xFFFFFFFF;
        return;
    }
    bpp = dv.ddpfPixelFormat.dwRGBBitCount;
    mask = bpp == 32 ? 0x00FFFFFF : 0xFFFF;
    marker = mask;
    for (y = 0; y < dv.dwHeight; y++)
        for (x = 0; x < dv.dwWidth; x++) {
            DWORD a = px_at(&ds, x, y) & mask, b = px_at(&dv, x, y) & mask, want = marker;
            BOOL inside = (LONG)x >= dr->left && (LONG)x < dr->right && (LONG)y >= dr->top && (LONG)y < dr->bottom;
            LONG ax, ay, bx, by;
            int k;
            if (inside && n) {
                inside = FALSE;
                for (k = 0; k < n; k++)
                    if ((LONG)x >= clip[k].left && (LONG)x < clip[k].right && (LONG)y >= clip[k].top &&
                        (LONG)y < clip[k].bottom)
                        inside = TRUE;
            }
            if (inside) {
                LONG mx = model_idx((LONG)x - dr->left, sr->left, sr->right - sr->left, dr->right - dr->left);
                LONG my = model_idx((LONG)y - dr->top, sr->top, sr->bottom - sr->top, dr->bottom - dr->top);
                want = bpp == 32 ? (DWORD)mx | (DWORD)my << 16 : (DWORD)(mx & 0xFF) | (DWORD)(my & 0xFF) << 8;
            }
            coords_of(a, bpp, &ax, &ay);
            coords_of(b, bpp, &bx, &by);
            if (b != want) {
                /* the model's exact boundaries: the engine truncates its
                 * 32.32 values and lands one source pixel lower there */
                LONG wx, wy;
                coords_of(want, bpp, &wx, &wy);
                if (b != marker && want != marker && wx - bx >= 0 && wx - bx <= 1 && wy - by >= 0 && wy - by <= 1)
                    res->model_off++;
                else
                    res->model_bad++;
            }
            if (a == b) res->exact++;
            else if (a != marker && b != marker && ax - bx >= -1 && ax - bx <= 1 && ay - by >= -1 && ay - by <= 1)
                res->near_++;
            else {
                res->far_++;
                if (shown++ < 3)
                    say("  at %lu,%lu: emulation took %ld,%ld, GPU %ld,%ld", x, y, ax, ay, bx, by);
            }
        }
    IDirectDrawSurface_Unlock(s, NULL);
    IDirectDrawSurface_Unlock(v, NULL);
}

static void test_stretch(LPDIRECTDRAW dd, LPDIRECTDRAWSURFACE va, LPDIRECTDRAWSURFACE vb, LPDIRECTDRAWSURFACE sa,
                         LPDIRECTDRAWSURFACE sb, DWORD bpp)
{
    static const RECT cases[8][2] = {           /* destination, source */
        { { 0, 0, 128, 128 }, { 0, 0, 256, 256 } },     { { 0, 0, 256, 256 }, { 0, 0, 64, 64 } },
        { { 0, 0, 256, 100 }, { 0, 0, 100, 256 } },     { { 3, 5, 203, 155 }, { 0, 0, 256, 256 } },
        { { 0, 0, 255, 3 }, { 9, 0, 16, 255 } },        { { 100, 100, 137, 141 }, { 7, 9, 10, 14 } },
        { { 0, 0, 256, 256 }, { 13, 17, 113, 117 } },   { { 0, 0, 640 / 3, 480 / 3 }, { 0, 0, 160, 120 } } };
    static const RECT clip_rects[2] = { { 0, 0, 77, 256 }, { 120, 33, 256, 201 } };
    LPDIRECTDRAWCLIPPER clip = NULL;
    STRETCH_RESULT res;
    HRESULT h1, h2;
    int c;
    char what[256];
    DDCOLORKEY ck;
    DWORD marker = bpp == 32 ? 0x00FFFFFF : 0xFFFF, flags;
    if (bpp == 8) {
        /* 8 bpp cannot carry coordinates: the format on the shrinks the
         * HAL reproduces exactly; the sampling is checked at 16/32 bpp */
        fill_pair(va, sa, 5);
        fill_pair(vb, sb, 6);
        blt_case("stretch 128x128 <- 256x256", bpp, vb, va, sb, sa, &cases[0][0], &cases[0][1], FALSE);
        blt_case("stretch 200x150 <- 256x256", bpp, vb, va, sb, sa, &cases[3][0], &cases[3][1], FALSE);
        return;
    }
    /* keyed passes: a key that no coordinate pixel has (24-bit compare at
     * 32 bpp; at 16 bpp 0xFFFF is (255,255), transparent for both) */
    ck.dwColorSpaceLowValue = ck.dwColorSpaceHighValue = bpp == 32 ? 0x00FFFFFF : 0xFFFF;
    IDirectDrawSurface_SetColorKey(va, DDCKEY_SRCBLT, &ck);
    IDirectDrawSurface_SetColorKey(sa, DDCKEY_SRCBLT, &ck);
    coord_fill(va, 0);
    coord_fill(sa, 0);
    for (c = 0; c < 13; c++) {
        int k = c < 9 ? c : c - 9;      /* 9..12: cases 0, 3, 6 and 7 keyed */
        const RECT *dr, *sr;
        if (c >= 9) k = c == 9 ? 0 : c == 10 ? 3 : c == 11 ? 6 : 7;
        dr = &cases[k < 8 ? k : 6][0];
        sr = &cases[k < 8 ? k : 6][1];
        flags = DDBLT_WAIT | (c >= 9 ? DDBLT_KEYSRC : 0);
        if (c == 8) {           /* case 6 again, clipped */
            struct { RGNDATAHEADER h; RECT r[2]; } rgn;
            ZeroMemory(&rgn, sizeof rgn);
            rgn.h.dwSize = sizeof rgn.h;
            rgn.h.iType = RDH_RECTANGLES;
            rgn.h.nCount = 2;
            rgn.h.nRgnSize = sizeof rgn.r;
            SetRect(&rgn.h.rcBound, 0, 0, 256, 256);
            rgn.r[0] = clip_rects[0];
            rgn.r[1] = clip_rects[1];
            if (FAILED(IDirectDraw_CreateClipper(dd, 0, &clip, NULL))) break;
            IDirectDrawClipper_SetClipList(clip, (LPRGNDATA)&rgn, 0);
            IDirectDrawSurface_SetClipper(vb, clip);
            IDirectDrawSurface_SetClipper(sb, clip);
        }
        if (c == 9 && clip) {
            IDirectDrawSurface_SetClipper(vb, NULL);
            IDirectDrawSurface_SetClipper(sb, NULL);
        }
        coord_fill(vb, marker);
        coord_fill(sb, marker);
        h1 = IDirectDrawSurface_Blt(vb, (LPRECT)dr, va, (LPRECT)sr, flags, NULL);
        h2 = IDirectDrawSurface_Blt(sb, (LPRECT)dr, sa, (LPRECT)sr, flags, NULL);
        stretch_compare(vb, sb, dr, sr, clip_rects, c == 8 ? 2 : 0, &res);
        wsprintfA(what, "stretch %lu bpp %s%s%ldx%ld <- %ldx%ld: %lu pixels one lower than meant, %lu wrong; against "
                  "the emulation %lu equal, %lu a neighbour, %lu further",
                  bpp, c >= 9 ? "keyed " : "", c == 8 ? "clipped " : "", dr->right - dr->left, dr->bottom - dr->top,
                  sr->right - sr->left, sr->bottom - sr->top, res.model_off, res.model_bad, res.exact, res.near_,
                  res.far_);
        /* the emulation is the reference where the rule was fitted to it:
         * 32 bpp, unkeyed, unclipped (docs/history/hardware-2026-12-13.md 2026-11-02) */
        check(h1 == h2 && res.model_bad == 0 && (bpp != 32 || c >= 8 || res.far_ == 0), what, h1);
    }
    if (clip) {
        IDirectDrawSurface_SetClipper(vb, NULL);
        IDirectDrawSurface_SetClipper(sb, NULL);
        IDirectDrawClipper_Release(clip);
    }
    IDirectDrawSurface_SetColorKey(va, DDCKEY_SRCBLT, NULL);
    IDirectDrawSurface_SetColorKey(sa, DDCKEY_SRCBLT, NULL);
}

/* Source pixels for the colour key cases: the key, a near miss (the key
 * with its unused top byte changed at 32 bpp, the low bit at 8/16) and
 * pattern colours, in blocks. */
static void fill_keyed(LPDIRECTDRAWSURFACE s, DWORD bpp, DWORD key, DWORD seed)
{
    DDSURFACEDESC sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) return;
    for (y = 0; y < sd.dwHeight; y++)
        for (x = 0; x < sd.dwWidth; x++) {
            DWORD sel = (x / 5 + y / 3 + seed) % 5, v;
            BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
            if (sel == 0) v = key;
            else if (sel == 1) v = bpp == 32 ? key ^ 0xFF000000u : key ^ 1;
            else v = (x * 2654435761u) ^ (y * 40503u) ^ seed;
            if (bpp == 8) *p = (BYTE)v;
            else if (bpp == 16) *(WORD *)p = (WORD)v;
            else *(DWORD *)p = v;
        }
    IDirectDrawSurface_Unlock(s, NULL);
}

static DWORD px_at(const DDSURFACEDESC *d, DWORD x, DWORD y)
{
    const BYTE *p = (const BYTE *)d->lpSurface + y * d->lPitch + x * (d->ddpfPixelFormat.dwRGBBitCount / 8);
    switch (d->ddpfPixelFormat.dwRGBBitCount) {
    case 8:  return *p;
    case 16: return *(const WORD *)p;
    default: return *(const DWORD *)p;
    }
}

/* The first few pixels where the GPU's result (v) and the emulation's (s)
 * differ, with the source (src, same position) and the background. */
static void dump_diff(LPDIRECTDRAWSURFACE v, LPDIRECTDRAWSURFACE s, LPDIRECTDRAWSURFACE src, DWORD bg_seed)
{
    DDSURFACEDESC dv, ds, dsrc;
    DWORD x, y, n = 0;
    ZeroMemory(&dv, sizeof dv);
    ZeroMemory(&ds, sizeof ds);
    ZeroMemory(&dsrc, sizeof dsrc);
    dv.dwSize = ds.dwSize = dsrc.dwSize = sizeof dv;
    if (FAILED(IDirectDrawSurface_Lock(v, NULL, &dv, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return;
    if (SUCCEEDED(IDirectDrawSurface_Lock(s, NULL, &ds, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        if (SUCCEEDED(IDirectDrawSurface_Lock(src, NULL, &dsrc, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
            for (y = 0; y < dv.dwHeight && n < 6; y++)
                for (x = 0; x < dv.dwWidth && n < 6; x++)
                    if (px_at(&dv, x, y) != px_at(&ds, x, y)) {
                        say("  at %lu,%lu: GPU %08lx, emulation %08lx, source %08lx (background seed %lu)", x, y,
                            px_at(&dv, x, y), px_at(&ds, x, y), px_at(&dsrc, x, y), bg_seed);
                        n++;
                    }
            IDirectDrawSurface_Unlock(src, NULL);
        }
        IDirectDrawSurface_Unlock(s, NULL);
    }
    IDirectDrawSurface_Unlock(v, NULL);
}

/* Pixels that differ, 32-bpp ones compared under mask. */
static DWORD compare_px(LPDIRECTDRAWSURFACE a, LPDIRECTDRAWSURFACE b, DWORD mask)
{
    DDSURFACEDESC da, db;
    DWORD x, y, bad = 0;
    ZeroMemory(&da, sizeof da);
    ZeroMemory(&db, sizeof db);
    da.dwSize = db.dwSize = sizeof da;
    if (FAILED(IDirectDrawSurface_Lock(a, NULL, &da, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return 0xFFFFFFFF;
    if (FAILED(IDirectDrawSurface_Lock(b, NULL, &db, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        IDirectDrawSurface_Unlock(a, NULL);
        return 0xFFFFFFFF;
    }
    for (y = 0; y < da.dwHeight; y++)
        for (x = 0; x < da.dwWidth; x++)
            if ((px_at(&da, x, y) ^ px_at(&db, x, y)) & mask) bad++;
    IDirectDrawSurface_Unlock(b, NULL);
    IDirectDrawSurface_Unlock(a, NULL);
    return bad;
}

/* Source colour keys against the emulation. At 32 bpp the surfaces are
 * X8R8G8B8: the unused top byte is not compared (the GPU writes 0xFF
 * there on keyed blits, hal32/blt.c). */
static void test_colorkey(LPDIRECTDRAWSURFACE va, LPDIRECTDRAWSURFACE vb, LPDIRECTDRAWSURFACE sa,
                          LPDIRECTDRAWSURFACE sb, DWORD bpp)
{
    static const RECT full = { 0, 0, 256, 256 }, part = { 30, 40, 230, 190 }, from = { 10, 0, 210, 150 };
    DDCOLORKEY ck;
    DDBLTFX fx;
    DWORD key = bpp == 8 ? 0x5A : bpp == 16 ? 0xF81F : 0x00FF00FF, bad, mask = bpp == 32 ? 0x00FFFFFF : 0xFFFFFFFF;
    HRESULT h1 = 0, h2 = 0;
    int c;
    char what[200];
    ck.dwColorSpaceLowValue = ck.dwColorSpaceHighValue = key;
    IDirectDrawSurface_SetColorKey(va, DDCKEY_SRCBLT, &ck);
    IDirectDrawSurface_SetColorKey(sa, DDCKEY_SRCBLT, &ck);
    for (c = 0; c < 2; c++) {          /* keyed stretches: test_stretch */
        fill_keyed(va, bpp, key, 7);
        fill_keyed(sa, bpp, key, 7);
        fill_pair(vb, sb, 60 + c);
        if (c == 0) {
            h1 = IDirectDrawSurface_Blt(vb, (LPRECT)&full, va, (LPRECT)&full, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
            h2 = IDirectDrawSurface_Blt(sb, (LPRECT)&full, sa, (LPRECT)&full, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
        } else if (c == 1) {
            ZeroMemory(&fx, sizeof fx);
            fx.dwSize = sizeof fx;
            fx.ddckSrcColorkey = ck;
            h1 = IDirectDrawSurface_Blt(vb, (LPRECT)&part, va, (LPRECT)&from, DDBLT_KEYSRCOVERRIDE | DDBLT_WAIT, &fx);
            h2 = IDirectDrawSurface_Blt(sb, (LPRECT)&part, sa, (LPRECT)&from, DDBLT_KEYSRCOVERRIDE | DDBLT_WAIT, &fx);
        } else {        /* keyed and shrunk */
            h1 = IDirectDrawSurface_Blt(vb, (LPRECT)&part, va, (LPRECT)&full, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
            h2 = IDirectDrawSurface_Blt(sb, (LPRECT)&part, sa, (LPRECT)&full, DDBLT_KEYSRC | DDBLT_WAIT, NULL);
        }
        bad = compare_px(vb, sb, mask);
        if (bad) dump_diff(vb, sb, sa, 60 + c);
        wsprintfA(what, "colour key %lu bpp %s: video %08lx, system %08lx, %lu pixels differ", bpp,
                  c == 0 ? "KEYSRC" : c == 1 ? "KEYSRCOVERRIDE 200x150" : "KEYSRC shrunk", h1, h2, bad);
        check(h1 == h2 && bad == 0, what, h1);
    }
    IDirectDrawSurface_SetColorKey(va, DDCKEY_SRCBLT, NULL);
    IDirectDrawSurface_SetColorKey(sa, DDCKEY_SRCBLT, NULL);
}

/* The primary as source: a region of the screen copied into a video
 * memory surface, compared with the same region read through Lock. */
static void test_primary_source(LPDIRECTDRAW dd)
{
    LPDIRECTDRAWSURFACE prim = NULL, v = NULL;
    DDSURFACEDESC sd, pd;
    RECT r = { 64, 32, 192, 160 }, z = { 0, 0, 128, 128 };
    HRESULT hr;
    DWORD x, y, row, bad = 0, Bpp;
    char what[160];
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (FAILED(IDirectDraw_CreateSurface(dd, &sd, &prim, NULL))) return;
    if (FAILED(make_plain(dd, 128, 128, FALSE, &v))) goto out;
    hr = IDirectDrawSurface_Blt(v, &z, prim, &r, DDBLT_WAIT, NULL);
    ZeroMemory(&sd, sizeof sd);
    ZeroMemory(&pd, sizeof pd);
    sd.dwSize = pd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface_Lock(v, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        if (SUCCEEDED(IDirectDrawSurface_Lock(prim, NULL, &pd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
            Bpp = pd.ddpfPixelFormat.dwRGBBitCount / 8;
            row = 128 * Bpp;
            for (y = 0; y < 128; y++) {
                const BYTE *a = (const BYTE *)sd.lpSurface + y * sd.lPitch;
                const BYTE *b = (const BYTE *)pd.lpSurface + (r.top + y) * pd.lPitch + r.left * Bpp;
                for (x = 0; x < row; x++)
                    if (a[x] != b[x]) bad++;
            }
            IDirectDrawSurface_Unlock(prim, NULL);
        }
        IDirectDrawSurface_Unlock(v, NULL);
    }
    wsprintfA(what, "bltcheck primary -> video memory 128x128: %lu bytes differ", bad);
    check(SUCCEEDED(hr) && bad == 0, what, hr);
out:
    if (v) IDirectDrawSurface_Release(v);
    IDirectDrawSurface_Release(prim);
}

static void vidmem(LPDIRECTDRAW2 dd2, DWORD *total, DWORD *free_)
{
    DDSCAPS caps;
    caps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    *total = *free_ = 0;
    if (dd2) IDirectDraw2_GetAvailableVidMem(dd2, &caps, total, free_);
}

/* One surface: create, write, read back, check where it lives. */
static void surface_rw(LPDIRECTDRAW dd, DWORD w, DWORD h, DWORD bpp)
{
    LPDIRECTDRAWSURFACE s;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    HRESULT hr = make_surface(dd, w, h, bpp, &s);
    DWORD bad;
    char what[160];
    if (FAILED(hr)) {
        wsprintfA(what, "create %lux%lu at %lu bpp in video memory", w, h, bpp);
        check(FALSE, what, hr);
        return;
    }
    IDirectDrawSurface_GetCaps(s, &caps);
    bytes(s, w + bpp, TRUE, &sd, &hr);
    bad = bytes(s, w + bpp, FALSE, &sd, &hr);
    wsprintfA(what, "%lux%lu at %lu bpp: caps %08lx, at %08lx pitch %ld, %lu wrong bytes of %lu", w, h,
              sd.ddpfPixelFormat.dwRGBBitCount, caps.dwCaps, (DWORD)sd.lpSurface, sd.lPitch, bad,
              sd.dwWidth * (sd.ddpfPixelFormat.dwRGBBitCount / 8) * sd.dwHeight);
    check(SUCCEEDED(hr) && bad == 0 && (caps.dwCaps & DDSCAPS_VIDEOMEMORY) && sd.lPitch % 64 == 0, what, hr);
    IDirectDrawSurface_Release(s);
}

/* ------------------------------------------------------- 16-bpp GDI readback
 * On a 16-bit desktop GDI's GetPixel reported each 5-bit channel one step
 * higher than DirectDraw wrote it (0x18 as 0x20, 0x30 as 0x38, 2026-11-06;
 * docs/ddi/runtime.md section 11). The pixel's bits are ours; what GetPixel
 * reports for them is not: Pixel and ColorInfo are DIBENG.DLL's
 * (drv16/dibthunk.asm forwards both), and the DIB engine widens each channel
 * to 8 bits by a rule of its own. Our part is the format it is told: FIVE6FIVE
 * at 16 bpp (drv16/modes.c), the 5:6:5 DirectDraw gets (drv16/dd.c) and the
 * scanout shows. A 5:5:5 reading of the written word cannot give what was seen
 * (word 0x1806, r 3 b 6, read as 5:5:5 is r 0x30 b 0x30, not r 0x20 b 0x38),
 * and DirectDraw's Lock writes plain memory, so the reading is the DIB
 * engine's widening, which nothing documents.
 *
 * So the expectation at 16 bpp is measured, not assumed: gdi16_calibrate
 * writes every value of each channel alone through DirectDraw (rows
 * GDI16_Y..+2), reads them back with GetPixel, and H0/H1 then expect a
 * pattern pixel to read as its three channels' measured values. That
 * still catches what would be ours: a wrong pitch, base or byte order
 * moves or mixes the channels of the combined pattern pixels; 5:5:5
 * against 5:6:5 fails the pure colours and the one-step bound. The rule
 * GDI uses is printed by name:
 *   shift      v << 3 (5 bits), v << 2 (6 bits): low bits zero
 *   replicate  v << 3 | v >> 2, v << 2 | v >> 4: the top bits repeated
 *   scale      (v * 255 + 15) / 31, (v * 255 + 31) / 63: rounded to 0..255
 *   step       (v + 1) << 3, (v + 1) << 2 for v > 0, at most 255: one
 *              step up, what 2026-11-06 looked like
 * The calibration is used only if every reading lies at or up to one step
 * above the shift rule, the pure colours agree both ways and the memory
 * still holds the written words afterwards; otherwise H0/H1 expect the
 * shift rule as before. "ddtest gdi16" runs only this. */
#define GDI16_X 100
#define GDI16_Y 240
static BYTE gdi16_r[32], gdi16_g[64], gdi16_b[32];     /* GetPixel's channel for each value DirectDraw wrote */
static BOOL gdi16_ok;

static BYTE rule5(int rule, DWORD v)
{
    switch (rule) {
    case 0: return (BYTE)(v << 3);
    case 1: return (BYTE)(v << 3 | v >> 2);
    case 2: return (BYTE)((v * 255 + 15) / 31);
    default: return (BYTE)(v ? ((v + 1) << 3 > 255 ? 255 : (v + 1) << 3) : 0);
    }
}

static BYTE rule6(int rule, DWORD v)
{
    switch (rule) {
    case 0: return (BYTE)(v << 2);
    case 1: return (BYTE)(v << 2 | v >> 4);
    case 2: return (BYTE)((v * 255 + 31) / 63);
    default: return (BYTE)(v ? ((v + 1) << 2 > 255 ? 255 : (v + 1) << 2) : 0);
    }
}

static const char *const rule_name[4] = { "shift", "replicate", "scale", "step" };

static COLORREF rule565(int rule, DWORD w)
{
    return RGB(rule5(rule, (w >> 11) & 31), rule6(rule, (w >> 5) & 63), rule5(rule, w & 31));
}

/* GetPixel's reading of a 5:6:5 word as the calibration predicts it */
static COLORREF gdi16_expect(DWORD w)
{
    if (!gdi16_ok) return rule565(0, w);
    return RGB(gdi16_r[(w >> 11) & 31], gdi16_g[(w >> 5) & 63], gdi16_b[w & 31]);
}

/* the first wrong pixel of H0/H1 at 16 bpp, with every rule's prediction */
static void gdi16_say_bad(int x, int y, DWORD w, COLORREF got, COLORREF want)
{
    say("pixel %d,%d: word %04lx, GDI reads %06lx, expected %06lx (shift %06lx, replicate %06lx, scale %06lx, "
        "step %06lx)", x, y, w, got, want, rule565(0, w), rule565(1, w), rule565(2, w), rule565(3, w));
}

/* One channel's readings in lines of 16, and which rule predicts all n;
 * returns the rule or -1. */
static int gdi16_report(const char *name, const BYTE *got, DWORD n)
{
    char line[160];
    int rule, best = -1, matches[4];
    DWORD v, i;
    for (v = 0; v < n; v += 16) {
        int len = wsprintfA(line, "gdi16: %s %2lu..%2lu read as", name, v, v + 15);
        for (i = v; i < v + 16; i++) len += wsprintfA(line + len, " %02x", got[i]);
        say("%s", line);
    }
    for (rule = 0; rule < 4; rule++) {
        matches[rule] = 0;
        for (v = 0; v < n; v++)
            if (got[v] == (n == 32 ? rule5(rule, v) : rule6(rule, v))) matches[rule]++;
        if (best < 0 && matches[rule] == (int)n) best = rule;
    }
    say("gdi16: %s (%d bits): shift %d, replicate %d, scale %d, step %d of %lu -> %s", name, n == 32 ? 5 : 6,
        matches[0], matches[1], matches[2], matches[3], n, best >= 0 ? rule_name[best] : "none of these");
    return best;
}

/* What GDI's SetPixel wrote for v = 0..n-1, as the channel's raw value */
static void gdi16_report_set(const char *what, const WORD *w, DWORD n, int shift, DWORD mask)
{
    char line[200];
    DWORD v, k;
    for (v = 0; v < n; v += 16) {
        int len = wsprintfA(line, "gdi16: SetPixel %s v %2lu..%2lu wrote", what, v, v + 15);
        for (k = v; k < v + 16; k++) len += wsprintfA(line + len, " %lu", (DWORD)(w[k] >> shift) & mask);
        say("%s", line);
    }
}

/* 1 if the 8-bit channel c is what a full (on) or empty (off) channel reads as */
static BOOL pure_channel(BYTE c, BOOL on, BYTE full)
{
    return on ? c >= full : c == 0;
}

/* prim: the desktop's primary at 16 bpp. Fills gdi16_r/g/b, sets gdi16_ok. */
static void gdi16_calibrate(LPDIRECTDRAWSURFACE prim)
{
    static const WORD pure[4] = { 0xF800, 0x07E0, 0x001F, 0xFFFF };
    static const COLORREF pure_rgb[4] = { RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255), RGB(255, 255, 255) };
    static WORD gdi_r[32], gdi_g[64], gdi_b[32], gdi_pure[4];
    DDSURFACEDESC sd;
    HDC dc;
    DWORD v, mem_bad = 0, out_of_bound = 0, pure_bad = 0;
    COLORREF dd_pure[4];
    int best_r, best_g, best_b, i;
    char what[200];

    gdi16_ok = FALSE;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
        check(FALSE, "H0 16 bpp: lock the primary for the GDI calibration", 0);
        return;
    }
#define PIX16(x, y) (*(WORD *)((BYTE *)sd.lpSurface + (DWORD)(y) * sd.lPitch + (DWORD)(x) * 2))
    for (v = 0; v < 64; v++) {
        if (v < 32) PIX16(GDI16_X + v, GDI16_Y) = (WORD)(v << 11);
        PIX16(GDI16_X + v, GDI16_Y + 1) = (WORD)(v << 5);
        if (v < 32) PIX16(GDI16_X + v, GDI16_Y + 2) = (WORD)v;
    }
    for (i = 0; i < 4; i++) PIX16(GDI16_X + i, GDI16_Y + 6) = pure[i];
    IDirectDrawSurface_Unlock(prim, NULL);

    dc = GetDC(NULL);
    for (v = 0; v < 64; v++) {
        if (v < 32) gdi16_r[v] = GetRValue(GetPixel(dc, GDI16_X + v, GDI16_Y));
        gdi16_g[v] = GetGValue(GetPixel(dc, GDI16_X + v, GDI16_Y + 1));
        if (v < 32) gdi16_b[v] = GetBValue(GetPixel(dc, GDI16_X + v, GDI16_Y + 2));
    }
    for (i = 0; i < 4; i++) dd_pure[i] = GetPixel(dc, GDI16_X + i, GDI16_Y + 6) & 0xFFFFFF;
    /* the other direction: the words GDI's own drawing makes of the shift
     * rule's colours (rows +3..+5) and of the pure colours */
    for (v = 0; v < 64; v++) {
        if (v < 32) SetPixelV(dc, GDI16_X + v, GDI16_Y + 3, RGB(v << 3, 0, 0));
        SetPixelV(dc, GDI16_X + v, GDI16_Y + 4, RGB(0, v << 2, 0));
        if (v < 32) SetPixelV(dc, GDI16_X + v, GDI16_Y + 5, RGB(0, 0, v << 3));
    }
    for (i = 0; i < 4; i++) SetPixelV(dc, GDI16_X + 4 + i, GDI16_Y + 6, pure_rgb[i]);
    GdiFlush();
    ReleaseDC(NULL, dc);

    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        check(FALSE, "H0 16 bpp: lock the primary to read the GDI calibration back", 0);
        return;
    }
    for (v = 0; v < 64; v++) {
        if (v < 32 && PIX16(GDI16_X + v, GDI16_Y) != (WORD)(v << 11)) mem_bad++;
        if (PIX16(GDI16_X + v, GDI16_Y + 1) != (WORD)(v << 5)) mem_bad++;
        if (v < 32 && PIX16(GDI16_X + v, GDI16_Y + 2) != (WORD)v) mem_bad++;
        if (v < 32) gdi_r[v] = PIX16(GDI16_X + v, GDI16_Y + 3);
        gdi_g[v] = PIX16(GDI16_X + v, GDI16_Y + 4);
        if (v < 32) gdi_b[v] = PIX16(GDI16_X + v, GDI16_Y + 5);
    }
    for (i = 0; i < 4; i++) {
        if (PIX16(GDI16_X + i, GDI16_Y + 6) != pure[i]) mem_bad++;
        gdi_pure[i] = PIX16(GDI16_X + 4 + i, GDI16_Y + 6);
    }
    IDirectDrawSurface_Unlock(prim, NULL);
#undef PIX16

    say("gdi16: DirectDraw wrote one channel per pixel at %d,%d (rows red, green, blue); GDI reads:", GDI16_X,
        GDI16_Y);
    best_r = gdi16_report("red  ", gdi16_r, 32);
    best_g = gdi16_report("green", gdi16_g, 64);
    best_b = gdi16_report("blue ", gdi16_b, 32);
    gdi16_report_set("RGB(v<<3,0,0), red", gdi_r, 32, 11, 31);
    gdi16_report_set("RGB(0,v<<2,0), green", gdi_g, 64, 5, 63);
    gdi16_report_set("RGB(0,0,v<<3), blue", gdi_b, 32, 0, 31);
    say("gdi16: pure colours: DirectDraw's f800 07e0 001f ffff read as %06lx %06lx %06lx %06lx; GDI's red, "
        "green, blue, white wrote %04x %04x %04x %04x", dd_pure[0], dd_pure[1], dd_pure[2], dd_pure[3],
        gdi_pure[0], gdi_pure[1], gdi_pure[2], gdi_pure[3]);

    for (v = 0; v < 64; v++) {
        DWORD lo = rule6(0, v);
        if (gdi16_g[v] < lo || gdi16_g[v] > lo + 4) out_of_bound++;
        if (v < 32) {
            lo = rule5(0, v);
            if (gdi16_r[v] < lo || gdi16_r[v] > lo + 8) out_of_bound++;
            if (gdi16_b[v] < lo || gdi16_b[v] > lo + 8) out_of_bound++;
        }
    }
    for (i = 0; i < 4; i++) {
        if (gdi_pure[i] != pure[i]) pure_bad++;
        if (!pure_channel(GetRValue(dd_pure[i]), (pure[i] & 0xF800) != 0, 0xF8) ||
            !pure_channel(GetGValue(dd_pure[i]), (pure[i] & 0x07E0) != 0, 0xFC) ||
            !pure_channel(GetBValue(dd_pure[i]), (pure[i] & 0x001F) != 0, 0xF8))
            pure_bad++;
    }
    wsprintfA(what, "H0 16 bpp: the words DirectDraw wrote are unchanged after GDI read them: %lu wrong", mem_bad);
    check(mem_bad == 0, what, 0);
    wsprintfA(what, "H0 16 bpp: GDI and DirectDraw agree on 5:6:5 (pure colours both ways): %lu wrong", pure_bad);
    check(pure_bad == 0, what, 0);
    wsprintfA(what, "H0 16 bpp: GetPixel at most one step above v<<3 for every channel value: %lu outside; "
              "GDI's rule: red %s, green %s, blue %s", out_of_bound, best_r >= 0 ? rule_name[best_r] : "other",
              best_g >= 0 ? rule_name[best_g] : "other", best_b >= 0 ? rule_name[best_b] : "other");
    check(out_of_bound == 0, what, 0);
    gdi16_ok = mem_bad == 0 && pure_bad == 0 && out_of_bound == 0;
    say("gdi16: H0/H1 expect %s", gdi16_ok ? "the measured readings" : "the shift rule (calibration not used)");
}

static void test_primary(LPDIRECTDRAW dd)
{
    LPDIRECTDRAWSURFACE prim = NULL;
    DDSURFACEDESC sd;
    HRESULT hr;
    HDC dc;
    int x, y, bad = 0, checked = 0;
    const int X0 = 100, Y0 = 100, N = 32;
    char what[160];

    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL);
    check(SUCCEEDED(hr), "H0 create the primary", hr);
    if (FAILED(hr)) return;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = IDirectDrawSurface_Lock(prim, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    wsprintfA(what, "H0 lock the primary: %lux%lu, pitch %ld, %lu bpp, at %08lx", sd.dwWidth, sd.dwHeight,
              sd.lPitch, sd.ddpfPixelFormat.dwRGBBitCount, (DWORD)sd.lpSurface);
    check(SUCCEEDED(hr), what, hr);
    if (FAILED(hr)) goto out;
    if (sd.ddpfPixelFormat.dwRGBBitCount >= 16) {
        DWORD bpp = sd.ddpfPixelFormat.dwRGBBitCount;
        for (y = 0; y < N; y++)
            for (x = 0; x < N; x++) {
                COLORREF c;
                BYTE *p = (BYTE *)sd.lpSurface + (Y0 + y) * sd.lPitch + (X0 + x) * (bpp / 8);
                DWORD v = pattern(x, y, bpp, &c);
                if (bpp == 32) *(DWORD *)p = v;
                else *(WORD *)p = (WORD)v;
            }
    }
    IDirectDrawSurface_Unlock(prim, NULL);
    if (sd.ddpfPixelFormat.dwRGBBitCount == 16) gdi16_calibrate(prim);
    if (sd.ddpfPixelFormat.dwRGBBitCount >= 16) {
        DWORD bpp = sd.ddpfPixelFormat.dwRGBBitCount;
        dc = GetDC(NULL);
        for (y = 0; y < N; y += 3)
            for (x = 0; x < N; x += 3) {
                COLORREF want, got;
                DWORD w = pattern(x, y, bpp, &want);
                if (bpp == 16) want = gdi16_expect(w);
                got = GetPixel(dc, X0 + x, Y0 + y) & 0xFFFFFF;
                checked++;
                if (got != want) {
                    if (!bad && bpp == 16) gdi16_say_bad(X0 + x, Y0 + y, w, got, want);
                    else if (!bad) say("pixel %d,%d: GDI reads %06lx, written %06lx", X0 + x, Y0 + y, got, want);
                    bad++;
                }
            }
        ReleaseDC(NULL, dc);
        wsprintfA(what, "H0 primary written through Lock, read back by GDI: %d of %d pixels right", checked - bad,
                  checked);
        check(bad == 0, what, 0);
    }
out:
    IDirectDrawSurface_Release(prim);
}

/* A video-memory surface blitted onto the primary (emulated until H2),
 * read back with GDI. Desktop mode, 16/32 bpp. */
static void test_blt_to_screen(LPDIRECTDRAW dd)
{
    LPDIRECTDRAWSURFACE prim = NULL, s = NULL;
    DDSURFACEDESC sd;
    RECT r;
    HRESULT hr;
    HDC dc;
    int x, y, bad = 0, checked = 0;
    const int X0 = 100, Y0 = 160, N = 32;
    DWORD bpp;
    char what[160];

    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (FAILED(IDirectDraw_CreateSurface(dd, &sd, &prim, NULL))) return;
    hr = make_surface(dd, N, N, 0, &s);
    if (FAILED(hr)) {
        check(FALSE, "H1 blit: create a surface in the primary's format", hr);
        goto out;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    if (FAILED(hr)) goto out;
    bpp = sd.ddpfPixelFormat.dwRGBBitCount;
    if (bpp < 16) {
        IDirectDrawSurface_Unlock(s, NULL);
        goto out;
    }
    for (y = 0; y < N; y++)
        for (x = 0; x < N; x++) {
            COLORREF c;
            BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch + x * (bpp / 8);
            DWORD v = pattern(x + 5, y + 9, bpp, &c);
            if (bpp == 32) *(DWORD *)p = v;
            else *(WORD *)p = (WORD)v;
        }
    IDirectDrawSurface_Unlock(s, NULL);
    SetRect(&r, X0, Y0, X0 + N, Y0 + N);
    hr = IDirectDrawSurface_Blt(prim, &r, s, NULL, DDBLT_WAIT, NULL);
    dc = GetDC(NULL);
    for (y = 0; y < N; y += 3)
        for (x = 0; x < N; x += 3) {
            COLORREF want, got;
            DWORD w = pattern(x + 5, y + 9, bpp, &want);
            if (bpp == 16) want = gdi16_expect(w);
            got = GetPixel(dc, X0 + x, Y0 + y) & 0xFFFFFF;
            checked++;
            if (got != want) {
                if (!bad && bpp == 16) gdi16_say_bad(X0 + x, Y0 + y, w, got, want);
                bad++;
            }
        }
    ReleaseDC(NULL, dc);
    wsprintfA(what, "H1 video-memory surface blitted to the primary, read back by GDI: %d of %d pixels right",
              checked - bad, checked);
    check(SUCCEEDED(hr) && bad == 0, what, hr);
out:
    if (s) IDirectDrawSurface_Release(s);
    IDirectDrawSurface_Release(prim);
}

static void test_surfaces(LPDIRECTDRAW dd, LPDIRECTDRAW2 dd2)
{
    LPDIRECTDRAWSURFACE many[64];
    DWORD total0, free0, total1, free1, total2, free2;
    HRESULT hr;
    int i, made = 0;
    char what[160];

    vidmem(dd2, &total0, &free0);
    say("video memory for offscreen surfaces: %lu KB, %lu KB free", total0 >> 10, free0 >> 10);
    check(total0 > 0, "H1 GetAvailableVidMem reports video memory", 0);

    surface_rw(dd, 300, 200, 0);
    surface_rw(dd, 300, 200, 8);
    surface_rw(dd, 300, 200, 16);
    surface_rw(dd, 300, 200, 32);
    surface_rw(dd, 1, 1, 32);
    surface_rw(dd, 2048, 2048, 32);              /* 16 MB */

    for (i = 0; i < 64; i++) {
        hr = make_surface(dd, 256, 256, 0, &many[i]);
        if (FAILED(hr)) break;
        made++;
    }
    vidmem(dd2, &total1, &free1);
    for (i = 0; i < made; i++) IDirectDrawSurface_Release(many[i]);
    vidmem(dd2, &total2, &free2);
    wsprintfA(what, "H1 64 surfaces of 256x256: %d made, free %lu KB -> %lu KB -> %lu KB", made, free0 >> 10,
              free1 >> 10, free2 >> 10);
    check(made == 64 && free1 < free0 && free2 == free0, what, hr);

    test_blt_to_screen(dd);
    test_primary_source(dd);
    test_bltcheck(dd);
}

/* ---------------------------------------------------------------- many
 * More surfaces than the 4096 the HAL had records for: 1000 textures of
 * 16x16x32 with 5 levels through IDirectDraw7 (each level a surface, a
 * surface handle and 4 KB), every level written when it is made and read
 * when all are there, then released in the order they were made. The times
 * of the first and the last 250 show whether the HAL's tables slow down
 * as they fill. `ddtest many full` goes on until CreateSurface refuses. */
#define MANY_LEVELS 5
#define MANY_MAX    3400
static LPDIRECTDRAWSURFACE7 many_t[MANY_MAX];

/* level l's words written (or compared): the wrong ones, ~0 when a level
 * is missing or not locked */
static DWORD many_rw(LPDIRECTDRAWSURFACE7 top, DWORD i, BOOL write)
{
    LPDIRECTDRAWSURFACE7 s = top, n;
    DWORD l, x, y, bad = 0;
    IDirectDrawSurface7_AddRef(s);
    for (l = 0; l < MANY_LEVELS; l++) {
        DDSURFACEDESC2 sd;
        DDSCAPS2 caps;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        if (FAILED(IDirectDrawSurface7_Lock(s, NULL, &sd, DDLOCK_WAIT, NULL))) { bad = ~0ul; break; }
        for (y = 0; y < sd.dwHeight; y++) {
            volatile DWORD *p = (volatile DWORD *)((BYTE *)sd.lpSurface + y * sd.lPitch);
            for (x = 0; x < sd.dwWidth; x++) {
                DWORD v = i << 11 | l << 8 | (y << 4 | x);
                if (write) p[x] = v;
                else if (p[x] != v) bad++;
            }
        }
        IDirectDrawSurface7_Unlock(s, NULL);
        if (l + 1 == MANY_LEVELS) break;
        ZeroMemory(&caps, sizeof caps);
        caps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP;
        if (FAILED(IDirectDrawSurface7_GetAttachedSurface(s, &caps, &n))) { bad = ~0ul; break; }
        IDirectDrawSurface7_Release(s);
        s = n;
    }
    IDirectDrawSurface7_Release(s);
    return bad;
}

static void test_many(LPDIRECTDRAW dd, LPDIRECTDRAW2 dd2, BOOL full)
{
    LPDIRECTDRAW7 dd7 = NULL;
    DWORD total, free0, free1, free2, want = full ? MANY_MAX : 1000, made, i, bad = 0, lost = 0, t0, run = 0,
          t[2] = { 0, 0 }, f[2] = { 0, 0 };
    HRESULT hr;
    char what[240];
    hr = IDirectDraw_QueryInterface(dd, &IID_IDirectDraw7, (void **)&dd7);
    if (FAILED(hr)) { check(FALSE, "many: IDirectDraw7", hr); return; }
    vidmem(dd2, &total, &free0);
    for (made = 0; made < want; made++) {
        DDSURFACEDESC2 sd;
        DWORD b;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT;
        sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY;
        sd.dwWidth = sd.dwHeight = 1 << (MANY_LEVELS - 1);
        sd.dwMipMapCount = MANY_LEVELS;
        pixfmt(&sd.ddpfPixelFormat, 32);
        t0 = GetTickCount();
        hr = IDirectDraw7_CreateSurface(dd7, &sd, &many_t[made], NULL);
        if (FAILED(hr)) break;
        t0 = GetTickCount() - t0;
        run = made % 250 ? run + t0 : t0;
        if (made % 250 == 249) t[made > 249] = run;
        if ((b = many_rw(many_t[made], made, TRUE)) != 0) lost++;
    }
    vidmem(dd2, &total, &free1);
    for (i = 0; i < made; i++) {
        DWORD b = many_rw(many_t[i], i, FALSE);
        if (b == ~0ul) lost++;
        else bad += b;
    }
    for (i = 0; i < made; i++) {
        t0 = GetTickCount();
        IDirectDrawSurface7_Release(many_t[i]);
        t0 = GetTickCount() - t0;
        run = i % 250 ? run + t0 : t0;
        if (i % 250 == 249) f[i > 249] = run;
    }
    vidmem(dd2, &total, &free2);
    say("info: many: 250 textures of %u levels: made in %lu ms first, %lu ms last; released in %lu ms first, %lu ms last",
        MANY_LEVELS, t[0], t[1], f[0], f[1]);
    wsprintfA(what, "many: %lu textures, %lu surfaces: %lu levels' words wrong, %lu textures not locked; free %lu KB -> %lu "
              "KB -> %lu KB", made, made * MANY_LEVELS, bad, lost, free0 >> 10, free1 >> 10, free2 >> 10);
    check((full ? made * MANY_LEVELS > 16000 && hr == DDERR_OUTOFVIDEOMEMORY : made == want) && !bad && !lost &&
          free1 < free0 && free2 == free0, what, hr);
    IDirectDraw7_Release(dd7);
}

/* ---------------------------------------------------------------- flip */

static HANDLE vxd_dev;
static DWORD fb_lin;                    /* VRAM 0 through BAR1 (GET_INFO bar1_lin) */

static BOOL vxd_open(void)
{
    struct nv50_info info;
    DWORD got;
    if (vxd_dev) return vxd_dev != INVALID_HANDLE_VALUE;
    vxd_dev = CreateFileA(NV50CORE_DEVICE_NAME, 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (vxd_dev == INVALID_HANDLE_VALUE) return FALSE;
    ZeroMemory(&info, sizeof info);
    if (!DeviceIoControl(vxd_dev, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL)) return FALSE;
    if (info.api_version != NV50CORE_API_VERSION) {
        check(FALSE, "nv50core.vxd: API version (ddtest and the VxD from different builds)", info.api_version);
        CloseHandle(vxd_dev);
        vxd_dev = INVALID_HANDLE_VALUE;
        return FALSE;
    }
    fb_lin = info.bar1_lin;
    return TRUE;
}

/* ---------------------------------------------------------------- reclaim
 * vxd/design.md "Processes and reclaim": a process that leaves without
 * releasing its DirectDraw objects. ddtest starts itself as a child ("ddtest
 * reclaim-exit" / "reclaim-kill"), which makes 6 offscreen surfaces of
 * 256x256x32 and 2 textures of 256x256x32 with 4 mip levels (2.6 MB), then
 * leaves without a Release: ExitProcess (DirectDraw's own cleanup runs in its
 * DLL_PROCESS_DETACH) or TerminateProcess (no DLL detach: only DirectDraw's
 * helper process or the VxD's Destroy_Process reclaim, vxd/process.c, can free
 * them). Its exit code is the KB it took. The parent then waits up to 10 s for
 * GetAvailableVidMem to come back to where it was and for the VxD's BO_STATS
 * to hold no more BOs than before and none waiting. After TerminateProcess the
 * HAL's own count follows DirectDraw's cleanup only: an info line, the VxD's
 * count is the check. */
static BOOL vxd_stats(struct nv50_bo_stats_out *s)
{
    DWORD got = 0;
    ZeroMemory(s, sizeof *s);
    return vxd_open() && DeviceIoControl(vxd_dev, NV50_IOCTL_BO_STATS, NULL, 0, s, sizeof *s, &got, NULL) &&
           got == sizeof *s;
}

static HRESULT make_texture(LPDIRECTDRAW dd, LPDIRECTDRAWSURFACE *out)
{
    DDSURFACEDESC sd;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY;
    sd.dwWidth = sd.dwHeight = 256;
    sd.dwMipMapCount = 4;
    pixfmt(&sd.ddpfPixelFormat, 32);
    *out = NULL;
    return IDirectDraw_CreateSurface(dd, &sd, out, NULL);
}

static void reclaim_child(BOOL kill)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAW2 dd2 = NULL;
    LPDIRECTDRAWSURFACE s;
    DWORD total, f0 = 0, f1 = 0, n = 0, nt = 0, i, code;
    if (FAILED(DirectDrawCreate(NULL, &dd, NULL))) ExitProcess(0);
    IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2);
    IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL);
    vidmem(dd2, &total, &f0);
    for (i = 0; i < 6; i++)
        if (SUCCEEDED(make_surface(dd, 256, 256, 32, &s))) n++;
    for (i = 0; i < 2; i++)
        if (SUCCEEDED(make_texture(dd, &s))) nt++;
    vidmem(dd2, &total, &f1);
    code = f0 > f1 ? (f0 - f1) >> 10 : 0;
    say("reclaim child (%s): %lu surfaces, %lu textures, %lu KB of video memory; leaving without a Release",
        kill ? "TerminateProcess" : "ExitProcess", n, nt, code);
    if (kill) TerminateProcess(GetCurrentProcess(), code);
    ExitProcess(code);
}

static void test_reclaim(LPDIRECTDRAW2 dd2)
{
    static const char *const how[2] = { "ExitProcess", "TerminateProcess" };
    struct nv50_bo_stats_out s0, s;
    char self[MAX_PATH], cmd[MAX_PATH + 32], what[300];
    DWORD k, total, free0, free1, code, t0;
    BOOL vstats;
    GetModuleFileNameA(NULL, self, sizeof self);
    for (k = 0; k < 2; k++) {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        vidmem(dd2, &total, &free0);
        vstats = vxd_stats(&s0);
        if (!vstats) say("info: reclaim: BO_STATS not answered (a VxD from before it): GetAvailableVidMem only");
        wsprintfA(cmd, "\"%s\" reclaim-%s", self, k ? "kill" : "exit");
        ZeroMemory(&si, sizeof si);
        si.cb = sizeof si;
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            check(FALSE, "reclaim: CreateProcess of ddtest itself", (HRESULT)GetLastError());
            return;
        }
        code = 0;
        if (WaitForSingleObject(pi.hProcess, 30000) != WAIT_OBJECT_0 || !GetExitCodeProcess(pi.hProcess, &code))
            code = 0;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        wsprintfA(what, "reclaim (%s): the child took %lu KB of video memory", how[k], code);
        check(code >= 1500, what, 0);
        t0 = GetTickCount();
        for (;;) {                      /* DirectDraw's helper and the VxD may take a moment */
            vidmem(dd2, &total, &free1);
            if (vstats) vxd_stats(&s);
            /* after TerminateProcess the HAL's count may never come back
             * (DirectDraw's helper did not clean up): the VxD's is enough
             * once 3 s have passed */
            if ((free1 == free0 || (k && GetTickCount() - t0 > 3000)) &&
                (!vstats || (s.count <= s0.count && s.kb <= s0.kb && !s.waiting)))
                break;
            if (GetTickCount() - t0 > 10000) break;
            Sleep(250);
        }
        wsprintfA(what, "reclaim (%s): GetAvailableVidMem %lu KB free before, %lu KB after (%lu ms)", how[k],
                  free0 >> 10, free1 >> 10, GetTickCount() - t0);
        if (k && free1 != free0) say("info: %s: the HAL's count follows DirectDraw's cleanup only", what);
        else check(free1 == free0, what, 0);
        if (vstats) {
            wsprintfA(what, "reclaim (%s): VxD BOs %lu (%lu KB) before, %lu (%lu KB) after, %lu waiting; reclaimed "
                      "since load %lu (%lu KB, %lu by this child), owned %lu, processes %lu",
                      how[k], s0.count, s0.kb, s.count, s.kb, s.waiting, s.reclaimed, s.reclaimed_kb,
                      s.reclaimed - s0.reclaimed, s.owned, s.processes);
            check(s.count <= s0.count && s.kb <= s0.kb && !s.waiting, what, 0);
        }
    }
}

/* where the desktop framebuffer starts in VRAM (API 5: 1 MiB on the native
 * path, out of the VBIOS's first 256 KB; 0 on VBE) */
static DWORD desktop_offset(void)
{
    struct nv50_info info;
    DWORD got;
    ZeroMemory(&info, sizeof info);
    if (!vxd_open() || !DeviceIoControl(vxd_dev, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL)) return 0;
    return info.fb_offset;
}

/* the native display path is up (API 4): the palette is the display
 * engine's LUT, not the VGA DAC */
static BOOL native_display(void)
{
    struct nv50_info info;
    DWORD got;
    ZeroMemory(&info, sizeof info);
    return vxd_open() && DeviceIoControl(vxd_dev, NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info, &got, NULL) &&
           info.disp_state == NV50_DISPS_UP;
}

static BOOL scan_status(struct nv50_scanout_status_out *st)
{
    DWORD got;
    ZeroMemory(st, sizeof *st);
    return vxd_open() && DeviceIoControl(vxd_dev, NV50_IOCTL_SCANOUT_STATUS, NULL, 0, st, sizeof *st, &got, NULL);
}

static DWORD reg_peek(DWORD off)
{
    struct nv50_reg_in in;
    struct nv50_reg_out out;
    DWORD got;
    in.offset = off;
    in.value = 0;
    out.value = 0xDEADDEAD;
    if (vxd_open()) DeviceIoControl(vxd_dev, NV50_IOCTL_REG_PEEK, &in, sizeof in, &out, sizeof out, &got, NULL);
    return out.value;
}

static BYTE port_in(WORD port)
{
    BYTE v;
    __asm__ volatile("inb %w1, %b0" : "=a"(v) : "d"(port));
    return v;
}

static void port_out(WORD port, BYTE v)
{
    __asm__ volatile("outb %b0, %w1" : : "a"(v), "d"(port));
}

/* H4: a palette on the 8-bit primary reaches the DAC. Read back through
 * the DAC ports (6 bits) and the display engine's mirror (0x619800 +
 * entry * 4: B, G, R bytes, rnndb PDISPLAY.VGA.PAL). */
static void test_palette(LPDIRECTDRAW dd, LPDIRECTDRAWSURFACE prim)
{
    static PALETTEENTRY pe[256], pe2[64];
    LPDIRECTDRAWPALETTE pal = NULL;
    HRESULT hr;
    DWORD i, bad_port = 0, bad_mmio6 = 0, bad_mmio8 = 0, t0, ms;
    char what[200];
    for (i = 0; i < 256; i++) {
        pe[i].peRed = (BYTE)i;
        pe[i].peGreen = (BYTE)(255 - i);
        pe[i].peBlue = (BYTE)(i * 7);
        pe[i].peFlags = 0;
    }
    hr = IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, pe, &pal, NULL);
    check(SUCCEEDED(hr), "palette: CreatePalette 256", hr);
    if (FAILED(hr)) return;
    hr = IDirectDrawSurface_SetPalette(prim, pal);
    check(SUCCEEDED(hr), "palette: attached to the primary", hr);
    Sleep(50);
    if (native_display()) {
        /* the colours go to the display engine's LUT in VRAM (PALETTE_SET);
         * the DAC ports and the VGA mirror do not show them: judged by
         * capture instead (docs/history/hardware-2026-12-13.md 2026-11-08) */
        hr = IDirectDrawPalette_SetEntries(pal, 0, 100, 64, pe);
        check(SUCCEEDED(hr), "palette: SetEntries on the native display (colours by capture, not the DAC)", hr);
        IDirectDrawPalette_Release(pal);
        return;
    }
    for (i = 0; i < 256; i++) {
        BYTE r, g, b;
        DWORD m = reg_peek(0x619800 + i * 4);
        port_out(0x3C7, (BYTE)i);
        r = port_in(0x3C9);
        g = port_in(0x3C9);
        b = port_in(0x3C9);
        if (r != pe[i].peRed >> 2 || g != pe[i].peGreen >> 2 || b != pe[i].peBlue >> 2) {
            if (!bad_port++) say("palette: entry %lu: DAC %02x %02x %02x, want %02x %02x %02x", i, r, g, b,
                                 pe[i].peRed >> 2, pe[i].peGreen >> 2, pe[i].peBlue >> 2);
        }
        if ((m & 0xFFFFFF) != ((DWORD)(pe[i].peRed >> 2) << 16 | (DWORD)(pe[i].peGreen >> 2) << 8 | (pe[i].peBlue >> 2)))
            bad_mmio6++;
        if ((m & 0xFFFFFF) != ((DWORD)pe[i].peRed << 16 | (DWORD)pe[i].peGreen << 8 | pe[i].peBlue)) bad_mmio8++;
        if (i == 1 || i == 200) say("palette: entry %lu mirror %08lx (set %02x %02x %02x)", i, m, pe[i].peRed,
                                    pe[i].peGreen, pe[i].peBlue);
    }
    wsprintfA(what, "palette: 256 entries in the DAC: %lu wrong by ports; mirror as 6-bit %lu wrong, as 8-bit %lu wrong",
              bad_port, bad_mmio6, bad_mmio8);
    check(bad_port == 0, what, 0);
    for (i = 0; i < 64; i++) {
        pe2[i].peRed = (BYTE)(i * 4);
        pe2[i].peGreen = 0x80;
        pe2[i].peBlue = (BYTE)(255 - i * 4);
        pe2[i].peFlags = 0;
    }
    hr = IDirectDrawPalette_SetEntries(pal, 0, 100, 64, pe2);
    Sleep(20);
    bad_port = 0;
    for (i = 0; i < 64; i++) {
        BYTE r, g, b;
        port_out(0x3C7, (BYTE)(100 + i));
        r = port_in(0x3C9);
        g = port_in(0x3C9);
        b = port_in(0x3C9);
        if (r != pe2[i].peRed >> 2 || g != pe2[i].peGreen >> 2 || b != pe2[i].peBlue >> 2) bad_port++;
    }
    wsprintfA(what, "palette: SetEntries 100..163: %lu wrong", bad_port);
    check(SUCCEEDED(hr) && bad_port == 0, what, hr);
    t0 = GetTickCount();
    for (i = 0; i < 100; i++) {
        pe[0].peRed = (BYTE)i;
        IDirectDrawPalette_SetEntries(pal, 0, 0, 256, pe);
    }
    ms = GetTickCount() - t0;
    say("palette: 100 x SetEntries of 256 entries: %lu ms", ms);
    IDirectDrawSurface_SetPalette(prim, NULL);
    IDirectDrawPalette_Release(pal);
}

static DWORD surf_ptr(LPDIRECTDRAWSURFACE s)
{
    DDSURFACEDESC sd;
    DWORD p = 0;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
        p = (DWORD)sd.lpSurface;
        IDirectDrawSurface_Unlock(s, NULL);
    }
    return p;
}

/* ddtest flipat: test_flip also reads every back buffer's fill back and
 * names the display starts it saw (the suite's output stays as it was);
 * flip_hold > 0: then shows the chain's last buffer for that many seconds */
static BOOL flip_detail;
static DWORD flip_hold;

/* For the capture card: the buffer furthest into VRAM (base + BACKS x
 * frame) on the screen, its top half red from the GPU's colour fill, its
 * bottom half green written by the CPU through Lock (BAR1), held for
 * flip_hold seconds. */
static void flip_hold_last(LPDIRECTDRAWSURFACE front, LPDIRECTDRAWSURFACE back, DWORD bpp, DWORD last)
{
    DWORD red = bpp == 8 ? 249 : bpp == 16 ? 0xF800 : 0xFF0000, green = bpp == 8 ? 250 : bpp == 16 ? 0x07E0 : 0x00FF00;
    DWORD k, x, y, at = 0, t0;
    DDSURFACEDESC sd;
    DDBLTFX fx;
    RECT r;
    MSG msg;
    HRESULT hr;
    char what[200];
    for (k = 0; k < 8 && at != last; k++) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        IDirectDrawSurface_GetSurfaceDesc(back, &sd);
        SetRect(&r, 0, 0, sd.dwWidth, sd.dwHeight / 2);
        ZeroMemory(&fx, sizeof fx);
        fx.dwSize = sizeof fx;
        fx.dwFillColor = red;
        IDirectDrawSurface_Blt(back, &r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        if (SUCCEEDED(IDirectDrawSurface_Lock(back, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
            for (y = sd.dwHeight / 2; y < sd.dwHeight; y++) {
                BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch;
                for (x = 0; x < sd.dwWidth; x++) {
                    if (bpp == 8) p[x] = (BYTE)green;
                    else if (bpp == 16) ((WORD *)p)[x] = (WORD)green;
                    else ((DWORD *)p)[x] = green;
                }
            }
            IDirectDrawSurface_Unlock(back, NULL);
        }
        hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
        if (FAILED(hr)) break;
        at = surf_ptr(front) - fb_lin;
    }
    wsprintfA(what, "flipat: HOLD %lu s: the display shows the buffer at VRAM %lx (want %lx): top half red (GPU fill), "
              "bottom half green (CPU through BAR1)", flip_hold, at, last);
    check(at == last, what, 0);
    t0 = GetTickCount();
    while (GetTickCount() - t0 < flip_hold * 1000) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(10);
    }
    say("flipat: HOLD done");
}

/* the GPU's colour fill of a back buffer read back by the CPU: rows 0, the
 * middle and the last, every pixel. The 2D engine writes through fb_gpu,
 * the CPU reads through BAR1's identity map: both views of the window
 * agree up to the chain's last byte. */
static void fill_readback(LPDIRECTDRAWSURFACE s, DWORD color, DWORD bpp, DWORD k)
{
    DDSURFACEDESC sd;
    DWORD rows[3], r, x, bad = 0, n = 0, first = 0, off;
    DWORD mask = bpp == 8 ? 0xFF : bpp == 16 ? 0xFFFF : 0xFFFFFF;
    char what[200];
    HRESULT hr;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (FAILED(hr)) {
        check(FALSE, "flipat: Lock the back buffer", hr);
        return;
    }
    rows[0] = 0;
    rows[1] = sd.dwHeight / 2;
    rows[2] = sd.dwHeight - 1;
    for (r = 0; r < 3; r++) {
        const BYTE *p = (const BYTE *)sd.lpSurface + rows[r] * sd.lPitch;
        for (x = 0; x < sd.dwWidth; x++, n++) {
            DWORD v = bpp == 8 ? p[x] : bpp == 16 ? ((const WORD *)p)[x] : ((const DWORD *)p)[x];
            if ((v & mask) != (color & mask) && !bad++) first = v;
        }
    }
    off = (DWORD)sd.lpSurface - fb_lin;
    IDirectDrawSurface_Unlock(s, NULL);
    wsprintfA(what, "flipat: flip %lu: back buffer at VRAM %lx..%lx filled %lx by the GPU, read through BAR1: %lu of %lu "
              "pixels wrong (first %lx)", k, off, off + (DWORD)sd.lPitch * sd.dwHeight, color & mask, bad, n, first);
    check(bad == 0, what, 0);
}

/* A new chain's buffers are black before anything draws (hal32/design.md
 * 7, "A new flip chain is black"): every buffer read through a Lock at every 16th
 * row, the front included (the earlier chains of test_modes left their
 * fill colours there). Then a back buffer written through a Lock before
 * the chain's first Flip shows what was written after that Flip. */
static void flip_new_black(LPDIRECTDRAWSURFACE front, LPDIRECTDRAWSURFACE back, DWORD bpp, DWORD backs)
{
    LPDIRECTDRAWSURFACE s = front, next;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DWORD k, y, x, lit = 0, n = 0, first = 0, wrong = 0, cpp = bpp / 8;
    char what[200];
    HRESULT hr;
    IDirectDrawSurface_AddRef(s);
    for (k = 0; k <= backs && s; k++) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        hr = IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
        if (SUCCEEDED(hr)) {
            for (y = 0; y < sd.dwHeight; y += 16) {
                const BYTE *p = (const BYTE *)sd.lpSurface + y * sd.lPitch;
                for (x = 0; x < sd.dwWidth * cpp; x++, n++)
                    if (p[x] && !lit++) first = k;
            }
            IDirectDrawSurface_Unlock(s, NULL);
        } else {
            lit++;
        }
        next = NULL;
        caps.dwCaps = DDSCAPS_FLIP;
        if (k < backs) IDirectDrawSurface_GetAttachedSurface(s, &caps, &next);
        IDirectDrawSurface_Release(s);
        s = next;
    }
    if (s) IDirectDrawSurface_Release(s);
    wsprintfA(what, "flip %lu bpp, %lu back: a new chain's %lu buffers are black before the first draw: %lu of %lu bytes "
              "not 0 (the first in buffer %lu)", bpp, backs, backs + 1, lit, n, first);
    check(lit == 0, what, 0);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    hr = IDirectDrawSurface_Lock(back, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    if (FAILED(hr)) {
        check(FALSE, "flip: Lock the back buffer to write it", hr);
        return;
    }
    for (y = 0; y < sd.dwHeight; y++) {
        BYTE *p = (BYTE *)sd.lpSurface + y * sd.lPitch;
        for (x = 0; x < sd.dwWidth * cpp; x++) p[x] = byte_at(x, y, 91);
    }
    IDirectDrawSurface_Unlock(back, NULL);
    hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(hr)) hr = IDirectDrawSurface_Lock(front, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (FAILED(hr)) {
        check(FALSE, "flip: the first Flip and a Lock of the front", hr);
        return;
    }
    for (y = 0; y < sd.dwHeight; y += 16) {
        const BYTE *p = (const BYTE *)sd.lpSurface + y * sd.lPitch;
        for (x = 0; x < sd.dwWidth * cpp; x++)
            if (p[x] != byte_at(x, y, 91)) wrong++;
    }
    IDirectDrawSurface_Unlock(front, NULL);
    wsprintfA(what, "flip %lu bpp, %lu back: a back buffer written through a Lock before the first Flip shows it after "
              "the Flip: %lu bytes wrong", bpp, backs, wrong);
    check(wrong == 0, what, 0);
}

static void test_flip(LPDIRECTDRAW dd, DWORD bpp, DWORD backs)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    struct nv50_scanout_status_out st;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DDBLTFX fx;
    HRESULT hr;
    DWORD i, t0, ms, bad = 0, in_vb = 0, mn = 0xFFFFFFFF, mx = 0, line, n_samples = 0, starts[8], nstarts = 0, j;
    char what[200];

    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = backs;
    hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL);
    wsprintfA(what, "flip %lu bpp: create a flip chain with %lu back buffer(s)", bpp, backs);
    check(SUCCEEDED(hr), what, hr);
    if (FAILED(hr)) return;
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    hr = IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
    if (FAILED(hr)) {
        check(FALSE, "flip: back buffer", hr);
        goto out;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    IDirectDrawSurface_GetSurfaceDesc(front, &sd);
    if (sd.ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY) {
        /* the HAL refused the chain (the VBE path's 16 MiB, docs/hw/display.md
         * "Framebuffer placement") and DirectDraw emulates it in system
         * memory: its flips never move the display start, nothing to judge */
        say("flip %lu bpp, %lu back: emulated: the chain is in system memory (front at %lx), the display start "
            "checks skipped", bpp, backs, surf_ptr(front));
        goto out;
    }
    flip_new_black(front, back, bpp, backs);
    /* each flip: the display's start is what DirectDraw now calls the front */
    for (i = 0; i < 6; i++) {
        ZeroMemory(&fx, sizeof fx);
        fx.dwSize = sizeof fx;
        fx.dwFillColor = (i * 0x3F) & (bpp == 8 ? 0xFF : bpp == 16 ? 0xFFFF : 0xFFFFFF);
        IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        if (flip_detail) fill_readback(back, fx.dwFillColor, bpp, i);
        hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
        if (FAILED(hr) || !scan_status(&st) || st.base != surf_ptr(front) - fb_lin) {
            if (!bad++) {
                struct nv50_scanout_status_out st2;
                Sleep(20);
                scan_status(&st2);
                say("flip %lu: hr %08lx, display start %lx (20 ms later %lx), front at %lx", i, hr, st.base, st2.base,
                    surf_ptr(front) - fb_lin);
            }
        } else {
            for (j = 0; j < nstarts && starts[j] != st.base; j++)
                ;
            if (j == nstarts && nstarts < 8) starts[nstarts++] = st.base;
        }
    }
    wsprintfA(what, "flip %lu bpp, %lu back: 6 flips, the display shows the front buffer after each: %lu wrong", bpp,
              backs, bad);
    check(bad == 0, what, 0);
    if (flip_detail) {
        /* the HAL's layout (hal32/surface.c chain_alloc): the front at the
         * framebuffer's base, the back buffers one frame (pitch x height in
         * 64 KB steps) apart after it; 6 flips show every buffer */
        DWORD base = desktop_offset(), frame, k, off_bad = 0;
        char list[100];
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        IDirectDrawSurface_GetSurfaceDesc(front, &sd);
        frame = ((DWORD)sd.lPitch * sd.dwHeight + 0xFFFF) & ~0xFFFFul;
        list[0] = 0;
        for (j = 0; j < nstarts; j++) {
            k = starts[j] >= base && frame ? (starts[j] - base) / frame : 0xFFFFFFFF;
            if (starts[j] < base || !frame || (starts[j] - base) % frame || k > backs) off_bad++;
            wsprintfA(list + lstrlenA(list), " %lx", starts[j]);
        }
        wsprintfA(what, "flipat: %lux%lux%lu, %lu back: display starts seen:%s (base %lx, frame %lx: want base + k x frame, "
                  "k = 0..%lu, each once)", sd.dwWidth, sd.dwHeight, bpp, backs, list, base, frame, backs);
        check(nstarts == backs + 1 && off_bad == 0, what, 0);
        if (flip_hold) flip_hold_last(front, back, bpp, base + backs * frame);
    }

    t0 = GetTickCount();
    for (i = 0; i < 120; i++) IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    ms = GetTickCount() - t0;
    say("flip %lu bpp, %lu back: 120 flips with DDFLIP_WAIT in %lu ms (%lu per second)", bpp, backs, ms,
        ms ? 120000 / ms : 0);
    {   /* the display's own frame (60, 75, 85 Hz...: the primary screen's refresh) */
        DWORD fus = measure_frame_us(), want;
        if (fus < 5000 || fus > 50000) fus = 16667;
        want = 120 * fus / 1000;
        wsprintfA(what, "flip: flips wait for the display (120 flips, want about %lu ms at %lu us a frame)", want, fus);
        check(ms >= want * 3 / 4 && ms <= want * 3 / 2, what, 0);

        t0 = GetTickCount();
        for (i = 0; i < 60; i++) IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL);
        ms = GetTickCount() - t0;
        want = 60 * fus / 1000;
        wsprintfA(what, "flip %lu bpp: 60 x WaitForVerticalBlank(BLOCKBEGIN) in %lu ms, want about %lu", bpp, ms, want);
        check(ms >= want * 9 / 10 && ms <= want * 6 / 5, what, 0);
    }

    /* over 100 ms (6 frames), not a fixed count: on the native 1080p
     * timing the blank is 45 of 1125 lines (0.67 ms) and 2000 fast calls
     * fit between two blanks (2026-11-08) */
    t0 = GetTickCount();
    for (i = 0; GetTickCount() - t0 < 100 && i < 1000000; i++) {
        hr = IDirectDraw_GetScanLine(dd, &line);
        if (hr == DDERR_VERTICALBLANKINPROGRESS) in_vb++;
        else if (SUCCEEDED(hr)) {
            if (line < mn) mn = line;
            if (line > mx) mx = line;
        }
    }
    n_samples = i;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    IDirectDraw_GetDisplayMode(dd, &sd);
    wsprintfA(what, "flip %lu bpp: GetScanLine 0..%lu seen %lu..%lu, %lu of %lu (100 ms) in vertical blank", bpp,
              sd.dwHeight - 1, mn, mx, in_vb, n_samples);
    check(mx < sd.dwHeight && in_vb > 0 && in_vb < n_samples, what, 0);
out:
    if (back) IDirectDrawSurface_Release(back);
    IDirectDrawSurface_Release(front);
    wsprintfA(what, "flip %lu bpp: chain released, the display shows offset %lx", bpp,
              scan_status(&st) ? st.base : 0xFFFFFFFF);
    check(scan_status(&st) && st.base == desktop_offset(), what, 0);
}

/* ddtest flipat W H [BPP [BACKS [HOLD]]]: test_flip in one exclusive mode
 * with BACKS back buffers (the suite runs it at 640x480 with 1 and, at
 * 32 bpp, 2), with the fill read back and the display starts named
 * (flip_detail), and with HOLD the last buffer held on the screen for
 * HOLD seconds: the large chains the 32 MiB scanout window holds
 * (1920x1200x32 with 2 back buffers ends at VRAM 0x1b70000 on the native
 * path). */
static void flip_at(LPDIRECTDRAW dd, HWND wnd, DWORD w, DWORD h, DWORD bpp, DWORD backs, DWORD hold)
{
    DDCAPS hal;
    HRESULT hr;
    char what[160];

    vxd_open();
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    check(SUCCEEDED(hr), "flipat: exclusive full screen", hr);
    if (FAILED(hr)) return;
    hr = IDirectDraw_SetDisplayMode(dd, w, h, bpp);
    wsprintfA(what, "flipat: SetDisplayMode %lux%lux%lu (framebuffer at VRAM %lx)", w, h, bpp, desktop_offset());
    check(SUCCEEDED(hr), what, hr);
    if (SUCCEEDED(hr)) {
        settle(wnd, TRUE);
        ZeroMemory(&hal, sizeof hal);
        hal.dwSize = sizeof hal;
        IDirectDraw_GetCaps(dd, &hal, NULL);
        say("flipat: %lux%lux%lu, %lu back buffer(s): video memory %lu KB, %lu KB free", w, h, bpp, backs,
            hal.dwVidMemTotal >> 10, hal.dwVidMemFree >> 10);
        flip_detail = TRUE;
        flip_hold = hold;
        test_flip(dd, bpp, backs);
        flip_detail = FALSE;
        flip_hold = 0;
    }
    hr = IDirectDraw_RestoreDisplayMode(dd);
    check(SUCCEEDED(hr), "flipat: RestoreDisplayMode", hr);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    SetWindowPos(wnd, NULL, 0, 0, 1, 1, SWP_NOZORDER);
}

/* The numbers after the word "flipat" on the command line into v[0..4]
 * (W, H, BPP 32, BACKS 1 and HOLD 0 when left out): 0 no "flipat", 1
 * usable, -1 not (W or H missing, BPP not 8/16/32, BACKS not 1-5, HOLD
 * over 600 s). */
static int flipat_args(DWORD *v)
{
    const char *c = GetCommandLineA();
    char t[16];
    int k = -1, n;
    v[0] = v[1] = v[4] = 0;
    v[2] = 32;
    v[3] = 1;
    if (*c == '"') {
        c++;
        while (*c && *c != '"') c++;
        if (*c) c++;
    } else {
        while (*c && *c != ' ' && *c != '\t') c++;
    }
    while (k < 5) {
        while (*c == ' ' || *c == '\t') c++;
        if (!*c) break;
        for (n = 0; *c && *c != ' ' && *c != '\t'; c++)
            if (n < (int)sizeof t - 1) t[n++] = *c;
        t[n] = 0;
        if (k < 0) {
            if (lstrcmpiA(t, "flipat") == 0) k = 0;
            continue;
        }
        if (t[0] < '0' || t[0] > '9') break;
        for (v[k] = 0, n = 0; t[n] >= '0' && t[n] <= '9'; n++) v[k] = v[k] * 10 + (DWORD)(t[n] - '0');
        k++;
    }
    if (k < 0) return 0;
    return k >= 2 && v[0] && v[1] && (v[2] == 8 || v[2] == 16 || v[2] == 32) && v[3] >= 1 && v[3] <= 5 && v[4] <= 600 ? 1
                                                                                                                       : -1;
}

/* Bytes != 0 in a surface, and the bounding box of them. */
static DWORD nonzero(LPDIRECTDRAWSURFACE s, RECT *box)
{
    DDSURFACEDESC sd;
    DWORD x, y, n = 0, row;
    SetRect(box, 100000, 100000, -1, -1);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return 0xFFFFFFFF;
    row = sd.dwWidth * (sd.ddpfPixelFormat.dwRGBBitCount / 8);
    for (y = 0; y < sd.dwHeight; y++)
        for (x = 0; x < row; x++)
            if (((const BYTE *)sd.lpSurface)[y * sd.lPitch + x]) {
                n++;
                if ((LONG)x < box->left) box->left = x;
                if ((LONG)y < box->top) box->top = y;
                if ((LONG)x > box->right) box->right = x;
                if ((LONG)y > box->bottom) box->bottom = y;
            }
    IDirectDrawSurface_Unlock(s, NULL);
    return n;
}

/* ddtest ddex1: DDEx1's frame (colour fill, GDI text through GetDC, Flip)
 * with the memory checked after each step (research, H5). */
static void ddex1_like(LPDIRECTDRAW dd, HWND wnd)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    struct nv50_scanout_status_out st;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DDBLTFX fx;
    HDC hdc;
    RECT box;
    HRESULT hr;
    DWORD n;
    int frame;
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    IDirectDraw_SetDisplayMode(dd, 640, 480, 8);
    settle(wnd, TRUE);
    vxd_open();
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    if (FAILED(hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
        say("ddex1: chain %08lx", hr);
        goto out;
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
    for (frame = 0; frame < 3; frame++) {
        n = nonzero(back, &box);
        say("ddex1 frame %d: back %lx before the fill: %lu bytes not 0", frame, surf_ptr(back) - fb_lin, n);
        ZeroMemory(&fx, sizeof fx);
        fx.dwSize = sizeof fx;
        fx.dwFillColor = 0;
        hr = IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        n = nonzero(back, &box);
        say("ddex1 frame %d: fill %08lx, then %lu bytes not 0", frame, hr, n);
        if ((hr = IDirectDrawSurface_GetDC(back, &hdc)) == DD_OK) {
            SetBkColor(hdc, RGB(0, 0, 255));
            SetTextColor(hdc, RGB(255, 255, 0));
            TextOut(hdc, 0, 0, "Page one of DDEx1", 17);
            TextOut(hdc, 200, 200, "middle", 6);
            IDirectDrawSurface_ReleaseDC(back, hdc);
        }
        n = nonzero(back, &box);
        say("ddex1 frame %d: GetDC %08lx, after the text %lu bytes not 0 in %ld,%ld-%ld,%ld", frame, hr, n, box.left,
            box.top, box.right, box.bottom);
        n = nonzero(front, &box);
        say("ddex1 frame %d: front %lx has %lu bytes not 0 in %ld,%ld-%ld,%ld", frame, surf_ptr(front) - fb_lin, n,
            box.left, box.top, box.right, box.bottom);
        hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
        scan_status(&st);
        n = nonzero(front, &box);
        say("ddex1 frame %d: flip %08lx, display start %lx, front %lx with %lu bytes not 0 in %ld,%ld-%ld,%ld", frame,
            hr, st.base, surf_ptr(front) - fb_lin, n, box.left, box.top, box.right, box.bottom);
    }
    Sleep(3000);        /* for the camera */
out:
    if (back) IDirectDrawSurface_Release(back);
    if (front) IDirectDrawSurface_Release(front);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ddtest look8/look16/look32: known pictures for the camera, 5 s each:
 * the primary alone, then a flip chain's front and back (research, H5). */
static DWORD look_px(DWORD bpp, int c)
{
    static const DWORD rgb[6] = { 0x000000, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0xFFFF00 };
    DWORD v = rgb[c];
    if (bpp == 8) return (DWORD)c;
    if (bpp == 16) return (v >> 8 & 0xF800) | (v >> 5 & 0x07E0) | (v >> 3 & 0x001F);
    return v;
}

static void look_draw(LPDIRECTDRAWSURFACE s, DWORD bpp, int kind)
{
    DDSURFACEDESC sd;
    DWORD x, y;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (FAILED(IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT, NULL))) {
        say("look: Lock failed");
        return;
    }
    for (y = 0; y < sd.dwHeight; y++) {
        BYTE *row = (BYTE *)sd.lpSurface + y * sd.lPitch;
        for (x = 0; x < sd.dwWidth; x++) {
            int c;
            if (kind == 0) c = x < sd.dwWidth / 3 ? 1 : x < sd.dwWidth * 2 / 3 ? 2 : 3;        /* bars R G B */
            else if (kind == 1) c = (x >= 100 && x < 200 && y >= 100 && y < 200) ? 4 : y < sd.dwHeight / 2 ? 1 : 2;
            else c = x < sd.dwWidth / 2 ? 3 : 5;                                              /* blue | yellow */
            if (bpp == 8) row[x] = (BYTE)look_px(bpp, c);
            else if (bpp == 16) ((WORD *)row)[x] = (WORD)look_px(bpp, c);
            else ((DWORD *)row)[x] = look_px(bpp, c);
        }
    }
    IDirectDrawSurface_Unlock(s, NULL);
}

/* Register snapshots for look/vlook: the VGA CR mirror and the heads'
 * timing blocks; the changes between two are logged. */
#define SNAP_N (64 + 128 + 128)
static void snap(DWORD *v)
{
    int i;
    for (i = 0; i < 64; i++) v[i] = reg_peek(0x619400 + i * 4);
    for (i = 0; i < 128; i++) v[64 + i] = reg_peek(0x610a00 + i * 4);
    for (i = 0; i < 128; i++) v[192 + i] = reg_peek(0x610f40 + i * 4);
}

static void snap_diff(const char *what, const DWORD *a, const DWORD *b)
{
    int i, n = 0;
    for (i = 0; i < SNAP_N; i++)
        if (a[i] != b[i]) {
            DWORD off = i < 64 ? 0x619400 + i * 4 : i < 192 ? 0x610a00 + (i - 64) * 4 : 0x610f40 + (i - 192) * 4;
            say("%s: %06lx %08lx -> %08lx", what, off, a[i], b[i]);
            n++;
        }
    say("%s: %d registers changed", what, n);
}

static WORD esc_dispstart(WORD x, WORD y)
{
    WORD in[3], out[3];
    HDC dc = GetDC(NULL);
    in[0] = 0;
    in[1] = x;
    in[2] = y;
    out[0] = 0;
    ExtEscape(dc, 0x4E39, sizeof in, (LPCSTR)in, sizeof out, (LPSTR)out);   /* NV50_ESC_DISPSTART: VBE 4F07 */
    ReleaseDC(NULL, dc);
    return out[0];
}

static void look(LPDIRECTDRAW dd, HWND wnd, DWORD bpp, BOOL vbios)
{
    static DWORD r0[SNAP_N], r1[SNAP_N], r2[SNAP_N];
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    LPDIRECTDRAWPALETTE pal = NULL;
    struct nv50_scanout_status_out st;
    static PALETTEENTRY pe[256];
    DDSURFACEDESC sd;
    DDSCAPS caps;
    HRESULT hr;
    int i;
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    hr = IDirectDraw_SetDisplayMode(dd, 640, 480, bpp);
    settle(wnd, TRUE);
    vxd_open();
    if (bpp == 8) {
        for (i = 0; i < 6; i++) {
            DWORD v = look_px(32, i);
            pe[i].peRed = (BYTE)(v >> 16);
            pe[i].peGreen = (BYTE)(v >> 8);
            pe[i].peBlue = (BYTE)v;
        }
        IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, pe, &pal, NULL);
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (SUCCEEDED(IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
        if (pal) IDirectDrawSurface_SetPalette(front, pal);
        look_draw(front, bpp, 0);
        scan_status(&st);
        say("look%lu 0: primary alone, red | green | blue bars; mode %08lx, start %lx, primary at %lx", bpp, hr,
            st.base, surf_ptr(front) - fb_lin);
        Sleep(5000);
        IDirectDrawSurface_Release(front);
        front = NULL;
    }
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    if (FAILED(hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
        say("look: chain %08lx", hr);
        goto out;
    }
    if (pal) IDirectDrawSurface_SetPalette(front, pal);
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
    look_draw(front, bpp, 1);
    look_draw(back, bpp, 2);
    scan_status(&st);
    say("look%lu 1: chain front, red top, green bottom, white box; start %lx, front at %lx", bpp, st.base,
        surf_ptr(front) - fb_lin);
    Sleep(5000);
    snap(r0);
    if (vbios) {
        DWORD off = surf_ptr(back) - fb_lin;
        hr = esc_dispstart(0, (WORD)(off / (640 * (bpp / 8))));
    } else {
        hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    }
    snap(r1);
    scan_status(&st);
    say("look%lu 2: after a %s, blue | yellow; %08lx, start %lx", bpp, vbios ? "VBE 4F07" : "flip", hr, st.base);
    snap_diff("look: first flip", r0, r1);
    Sleep(5000);
    if (vbios) hr = esc_dispstart(0, 0);
    else hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    snap(r2);
    scan_status(&st);
    {
        RECT box;
        DWORD nf = nonzero(front, &box), nb;
        RECT bb;
        nb = nonzero(back, &bb);
        say("look%lu 3: back, red top, green bottom, white box; %08lx, start %lx; front at %lx: %lu bytes not 0 in "
            "%ld,%ld-%ld,%ld; back at %lx: %lu", bpp, hr, st.base, surf_ptr(front) - fb_lin, nf, box.left, box.top,
            box.right, box.bottom, surf_ptr(back) - fb_lin, nb);
    }
    snap_diff("look: second flip", r1, r2);
    Sleep(10000);
out:
    if (back) IDirectDrawSurface_Release(back);
    if (front) IDirectDrawSurface_Release(front);
    if (pal) IDirectDrawPalette_Release(pal);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ddtest flip3: does a pending blit on the back buffer defer the first
 * flip of a triple-buffered chain? (research, H3) */
static void flip3(LPDIRECTDRAW dd, HWND wnd)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    struct nv50_scanout_status_out st;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DDBLTFX fx;
    HRESULT hr;
    int k, round;
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    IDirectDraw_SetDisplayMode(dd, 640, 480, 32);
    settle(wnd, TRUE);
    vxd_open();
    for (round = 0; round < 4; round++) {
        BOOL wait_blt = round & 1, do_blt = round < 2 || round == 3;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
        sd.dwBackBufferCount = 2;
        if (FAILED(hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) break;
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
        if (do_blt) {
            ZeroMemory(&fx, sizeof fx);
            fx.dwSize = sizeof fx;
            fx.dwFillColor = 0x123456;
            IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        }
        if (wait_blt)
            for (k = 0; k < 1000 && IDirectDrawSurface_GetBltStatus(back, DDGBS_ISBLTDONE) != DD_OK; k++)
                Sleep(1);
        hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
        scan_status(&st);
        say("flip3 round %d (blit %d, waited for it %d): hr %08lx, display start %lx, front %lx", round, do_blt,
            wait_blt, hr, st.base, surf_ptr(front) - fb_lin);
        Sleep(100);
        scan_status(&st);
        say("flip3 round %d: 100 ms later the display start is %lx", round, st.base);
        if (back) IDirectDrawSurface_Release(back);
        back = NULL;
        IDirectDrawSurface_Release(front);
        front = NULL;
    }
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ddtest fliptrace: after each of 20 flips, the display start and the
 * line over about two frames, every change logged (research, H3). */
static void flip_trace(LPDIRECTDRAW dd, HWND wnd)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    struct nv50_scanout_status_out st;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    HRESULT hr;
    DWORD i, k, last_base, t0, want;
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    IDirectDraw_SetDisplayMode(dd, 640, 480, 32);
    settle(wnd, TRUE);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    if (FAILED(hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
        say("fliptrace: no chain %08lx", hr);
        goto out;
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
    for (i = 0; i < 20; i++) {
        hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
        want = surf_ptr(front) - fb_lin;
        scan_status(&st);
        last_base = st.base;
        say("fliptrace %lu: hr %08lx, front %lx, start %lx at line %lu", i, hr, want, st.base, st.line);
        t0 = GetTickCount();
        for (k = 0; GetTickCount() - t0 < 40; k++) {
            scan_status(&st);
            if (st.base != last_base) {
                say("fliptrace %lu: sample %lu (%lu ms), line %lu: start %lx -> %lx", i, k, GetTickCount() - t0,
                    st.line, last_base, st.base);
                last_base = st.base;
            }
        }
    }
out:
    if (back) IDirectDrawSurface_Release(back);
    if (front) IDirectDrawSurface_Release(front);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ddtest rate: the refresh as the line counter shows it against what
 * SCANOUT_STATUS reports (frame_us), and flips a second the way Donuts
 * flips (Flip without DDFLIP_WAIT, again while WASSTILLDRAWING). */
static void flip_rate(LPDIRECTDRAW dd, HWND wnd)
{
    static const DWORD depths[3] = { 8, 16, 32 };
    int d;
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    {
        /* the clocks games measure frame rates with, against QPC (which the
         * line counter above agrees with) */
        typedef DWORD(WINAPI * TGT)(void);
        HMODULE mm = LoadLibraryA("WINMM.DLL");
        TGT tgt = mm ? (TGT)GetProcAddress(mm, "timeGetTime") : NULL;
        DWORD tg0, tc0;
        QueryPerformanceCounter(&a);
        tg0 = tgt ? tgt() : 0;
        tc0 = GetTickCount();
        Sleep(3000);
        QueryPerformanceCounter(&b);
        say("rate: in %lu us by QPC: timeGetTime %lu ms, GetTickCount %lu ms",
            (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart), tgt ? tgt() - tg0 : 0, GetTickCount() - tc0);
    }
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    for (d = 0; d < 3; d++) {
        LPDIRECTDRAWSURFACE front = NULL;
        struct nv50_scanout_status_out st;
        DDSURFACEDESC sd;
        HRESULT hr;
        DWORD wraps = 0, prev, i, retries = 0, early = 0, us;
        IDirectDraw_SetDisplayMode(dd, 640, 480, depths[d]);
        settle(wnd, TRUE);
        scan_status(&st);
        say("rate %lu bpp: head %lu, total %lu lines, active %lu..%lu, sync end %lu, frame_us %lu", depths[d], st.head,
            st.total, st.active_first, st.active_end, st.sync_end, st.frame_us);
        prev = st.line;
        QueryPerformanceCounter(&a);
        do {
            scan_status(&st);
            if (st.line < prev) wraps++;
            prev = st.line;
            QueryPerformanceCounter(&b);
        } while ((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart < 1000);
        us = (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
        say("rate %lu bpp: %lu line counter wraps in %lu us: %lu us a frame", depths[d], wraps, us, wraps ? us / wraps : 0);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
        sd.dwBackBufferCount = 1;
        if (FAILED(hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
            say("rate: no chain %08lx", hr);
            continue;
        }
        IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
        QueryPerformanceCounter(&a);
        for (i = 0; i < 120; i++) {
            LARGE_INTEGER c0, c1;
            QueryPerformanceCounter(&c0);
            while ((hr = IDirectDrawSurface_Flip(front, NULL, 0)) == DDERR_WASSTILLDRAWING) retries++;
            QueryPerformanceCounter(&c1);
            if (i && (c1.QuadPart - c0.QuadPart) * 1000000 / f.QuadPart < 12000) early++;
        }
        QueryPerformanceCounter(&b);
        us = (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
        say("rate %lu bpp: 120 flips in %lu us = %lu.%lu a second; %lu WASSTILLDRAWING; %lu flips came < 12 ms "
            "after the previous", depths[d], us, 120000000 / us, 120000000 % us * 10 / us, retries, early);
        IDirectDrawSurface_Release(front);
    }
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ddtest latch: when does the display take a new CRTC start? White at
 * line L1, black again at line L2 (same or next frame), 8 black frames,
 * repeated for 6 s per case; the camera records whether white frames
 * reach the screen (research for flip.c, H5). The start is written
 * straight through the VxD, not through Flip. */
static BOOL base_set(DWORD off)
{
    struct nv50_scanout_base_in in;
    DWORD got;
    in.vram_offset = off;
    in.wait_vblank = 0;
    return DeviceIoControl(vxd_dev, NV50_IOCTL_SCANOUT_BASE, &in, sizeof in, NULL, 0, &got, NULL);
}

/* until the line counter passes line l (prev < l <= line, or a wrap
 * that lands at or after l); gives up after 50 ms */
static DWORD wait_line(DWORD l)
{
    struct nv50_scanout_status_out st;
    DWORD prev, t0 = GetTickCount();
    scan_status(&st);
    prev = st.line;
    for (;;) {
        scan_status(&st);
        if ((prev < l && st.line >= l) || (st.line < prev && st.line >= l)) return st.line;
        prev = st.line;
        if (GetTickCount() - t0 > 50) return 0xFFFFFFFF;
    }
}

static void wait_wrap(void)
{
    struct nv50_scanout_status_out st;
    DWORD prev, t0 = GetTickCount();
    scan_status(&st);
    prev = st.line;
    while (GetTickCount() - t0 < 50) {
        scan_status(&st);
        if (st.line < prev) return;
        prev = st.line;
    }
}

struct latch_case { DWORD l1, l2, next; };
static const struct latch_case latch_cases1[6] = {
    { 100, 300, 0 }, { 100, 5, 1 }, { 520, 5, 1 }, { 520, 40, 1 }, { 505, 5, 1 }, { 200, 200, 1 } };
static const struct latch_case latch_cases2[8] = {
    { 350, 5, 1 }, { 420, 5, 1 }, { 450, 5, 1 }, { 465, 5, 1 }, { 475, 5, 1 }, { 480, 5, 1 }, { 485, 5, 1 }, { 495, 5, 1 } };

static const struct latch_case latch_cases3[8] = {
    { 700, 5, 1 }, { 755, 5, 1 }, { 762, 5, 1 }, { 766, 5, 1 }, { 770, 5, 1 }, { 776, 5, 1 }, { 790, 5, 1 }, { 803, 5, 1 } };

static void latch_probe(LPDIRECTDRAW dd, HWND wnd, const struct latch_case *cases, int ncases, DWORD w, DWORD h)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DDBLTFX fx;
    DWORD a, b, k, n, at1, at2, bad;
    int c;
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    IDirectDraw_SetDisplayMode(dd, w, h, 32);
    settle(wnd, TRUE);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    if (FAILED(IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
        say("latch: no chain");
        goto out;
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
    fx_fill(&fx, 0);
    IDirectDrawSurface_Blt(front, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    fx_fill(&fx, 0xFFFFFF);
    IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    a = surf_ptr(front) - fb_lin;
    b = surf_ptr(back) - fb_lin;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    base_set(a);
    Sleep(3000);
    for (c = 0; c < ncases; c++) {
        DWORD t0;
        say("latch %d: start, white at line %lu, black at line %lu of the %s frame", c, cases[c].l1, cases[c].l2,
            cases[c].next ? "next" : "same");
        t0 = GetTickCount();
        n = bad = 0;
        while (GetTickCount() - t0 < 6000) {
            at1 = wait_line(cases[c].l1);
            base_set(b);
            if (cases[c].next) wait_wrap();
            at2 = wait_line(cases[c].l2);
            base_set(a);
            if (at1 > cases[c].l1 + 3 || at2 > cases[c].l2 + 3) bad++;
            n++;
            for (k = 0; k < 8; k++) wait_wrap();
        }
        say("latch %d: end, %lu cycles, %lu with a write more than 3 lines late", c, n, bad);
        Sleep(2000);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    base_set(a);
out:
    if (back) IDirectDrawSurface_Release(back);
    if (front) IDirectDrawSurface_Release(front);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ddtest band: where the picture lies on the line counter. 640x480x8,
 * black screen with grey rows 0-1, 239-240 and 478-479; each frame palette
 * entry 0 turns white at line x1 and black at line x2 (the DAC changes at
 * once), so a photo shows a white band over the screen rows the display
 * sends while the counter is in [x1, x2). */
static void pal_set(DWORD first, DWORD count, const DWORD *rgb)
{
    static struct nv50_palette_set_in in;
    DWORD got, i;
    in.first = first;
    in.count = count;
    for (i = 0; i < count; i++) in.rgb[i] = rgb[i];
    DeviceIoControl(vxd_dev, NV50_IOCTL_PALETTE_SET, &in, sizeof in, NULL, 0, &got, NULL);
}

static void band_probe(LPDIRECTDRAW dd, HWND wnd)
{
    static const DWORD bands[3][2] = { { 100, 140 }, { 400, 440 }, { 500, 60 } };
    static const DWORD black = 0, white = 0xFFFFFF, grey[2] = { 0, 0x808080 };
    LPDIRECTDRAWSURFACE prim = NULL;
    DDSURFACEDESC sd;
    DWORD y, x;
    int c;
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    IDirectDraw_SetDisplayMode(dd, 640, 480, 8);
    settle(wnd, TRUE);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (FAILED(IDirectDraw_CreateSurface(dd, &sd, &prim, NULL))) {
        say("band: no primary");
        goto out;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    if (SUCCEEDED(IDirectDrawSurface_Lock(prim, NULL, &sd, DDLOCK_WAIT, NULL))) {
        for (y = 0; y < 480; y++)
            for (x = 0; x < 640; x++)
                ((BYTE *)sd.lpSurface)[y * sd.lPitch + x] =
                    (BYTE)(y <= 1 || y == 239 || y == 240 || y >= 478 || x <= 1 || x >= 638 ? 1 : 0);
        IDirectDrawSurface_Unlock(prim, NULL);
    }
    pal_set(0, 2, grey);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (c = 0; c < 3; c++) {
        DWORD t0 = GetTickCount();
        say("band %d: start, white from line %lu to line %lu", c, bands[c][0], bands[c][1]);
        while (GetTickCount() - t0 < 6000) {
            wait_line(bands[c][0]);
            pal_set(0, 1, &white);
            wait_line(bands[c][1]);
            pal_set(0, 1, &black);
        }
        say("band %d: end", c);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
out:
    if (prim) IDirectDrawSurface_Release(prim);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
}

/* ---------------------------------------------------------------- vsync (T3)
 * The driver's vsync and frame-limit settings (api.h struct nv50_settings,
 * docs/history/plans/drivertab-plan.md T3) against the application's DDFLIP
 * flags: per case the settings are set through the VxD (SETTINGS_SET), a new
 * chain is made (the HAL reads the settings there), and the flips accepted in
 * 2 s are counted, each frame a colour fill of the back buffer, against
 * the refresh measured on the display's line counter. A held case must
 * run at refresh / n (within 4 % and 2 flips); a case that is not held at
 * least at 1.5 x refresh, and without DDFLIP_WAIT it must never see
 * DDERR_WASSTILLDRAWING. After each case's last flip and 60 ms of HAL
 * calls (GetScanLine) the display must show the front buffer: with vsync
 * off the last start waits for the take point and is written by the first
 * HAL call after it. The settings the run found are put back at the end. */

static struct nv50_settings saved_settings;
static BOOL have_saved;

static BOOL settings_io(DWORD code, struct nv50_settings *in, struct nv50_settings *out)
{
    DWORD got = 0;
    return vxd_open() && DeviceIoControl(vxd_dev, code, in, in ? sizeof *in : 0, out, out ? sizeof *out : 0, &got, NULL) &&
           (!out || got == sizeof *out);
}

/* vsync and the frame limit (fps_max, 0 none) for what follows; the other
 * settings stay */
static BOOL set_policy(DWORD vsync, DWORD fps)
{
    struct nv50_settings s, got;
    if (!settings_io(NV50_IOCTL_SETTINGS_GET, NULL, &s)) return FALSE;
    s.vsync = vsync;
    s.fps_max = fps;
    return settings_io(NV50_IOCTL_SETTINGS_SET, &s, &got) && got.vsync == vsync && got.fps_max == fps;
}

static void settings_save(void)
{
    if (have_saved) return;
    have_saved = settings_io(NV50_IOCTL_SETTINGS_GET, NULL, &saved_settings);
    if (have_saved)
        say("settings: found vsync %lu, frame limit %lu fps (0 none; gen %lu); the run sets its own and puts these back",
            saved_settings.vsync, saved_settings.fps_max, saved_settings.gen);
}

static void settings_restore(void)
{
    struct nv50_settings got;
    if (!have_saved) return;
    have_saved = FALSE;
    if (settings_io(NV50_IOCTL_SETTINGS_SET, &saved_settings, &got))
        say("settings: put back: vsync %lu, frame limit %lu fps (0 none)", got.vsync, got.fps_max);
    else
        check(FALSE, "settings: putting the ones found back (SETTINGS_SET)", GetLastError());
}

/* microseconds a frame, on the line counter: 30 wraps timed with QPC */
static DWORD measure_frame_us(void)
{
    struct nv50_scanout_status_out st;
    LARGE_INTEGER f, a, b;
    DWORD prev, wraps = 0, t0 = GetTickCount();
    QueryPerformanceFrequency(&f);
    if (!scan_status(&st)) return 0;
    prev = st.line;
    for (;;) {                          /* the first wrap starts the clock */
        if (!scan_status(&st) || GetTickCount() - t0 > 200) return 0;
        if (st.line < prev) break;
        prev = st.line;
    }
    QueryPerformanceCounter(&a);
    prev = st.line;
    while (wraps < 30 && GetTickCount() - t0 < 1500) {
        if (!scan_status(&st)) return 0;
        if (st.line < prev) wraps++;
        prev = st.line;
    }
    QueryPerformanceCounter(&b);
    return wraps == 30 ? (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart / 30) : 0;
}

/* The frame limit is fps_max since 2026-11-10: `div` asks for the limit
 * refresh / div, rounded to the 5 fps steps (30 / 20 / 15 at 60 Hz: the
 * cases assume a 60 Hz mode), `fps` for an absolute one. */
struct vcase {
    DWORD vsync, div, fps, flags;
    DWORD n;                            /* refreshes a flip, 0 = not held for the display */
    const char *what;
};

static const struct vcase vcases[] = {
    { NV50_VSYNC_APP, 1, 0, DDFLIP_WAIT, 1, "application, DDFLIP_WAIT: one flip a refresh" },
    { NV50_VSYNC_APP, 1, 0, 0, 1, "application, no DDFLIP_WAIT (Donuts' loop): one a refresh" },
    { NV50_VSYNC_APP, 1, 0, DDFLIP_WAIT | DDFLIP_NOVSYNC, 0, "application, DDFLIP_NOVSYNC: not held" },
    { NV50_VSYNC_APP, 1, 0, DDFLIP_WAIT | DDFLIP_INTERVAL2, 2, "application, DDFLIP_INTERVAL2" },
    { NV50_VSYNC_APP, 1, 0, DDFLIP_WAIT | DDFLIP_INTERVAL3, 3, "application, DDFLIP_INTERVAL3" },
    { NV50_VSYNC_APP, 1, 0, DDFLIP_WAIT | DDFLIP_INTERVAL4, 4, "application, DDFLIP_INTERVAL4" },
    { NV50_VSYNC_ON, 1, 0, DDFLIP_WAIT | DDFLIP_NOVSYNC, 1, "vsync on: DDFLIP_NOVSYNC ignored" },
    { NV50_VSYNC_ON, 1, 0, DDFLIP_WAIT | DDFLIP_INTERVAL2, 1, "vsync on: DDFLIP_INTERVAL2 ignored" },
    { NV50_VSYNC_OFF, 1, 0, DDFLIP_WAIT, 0, "vsync off, DDFLIP_WAIT: not held" },
    { NV50_VSYNC_OFF, 1, 0, 0, 0, "vsync off, no DDFLIP_WAIT: never WASSTILLDRAWING" },
    { NV50_VSYNC_OFF, 1, 0, DDFLIP_WAIT | DDFLIP_INTERVAL3, 0, "vsync off: DDFLIP_INTERVAL3 ignored" },
    { NV50_VSYNC_APP, 2, 0, DDFLIP_WAIT, 2, "frame limit 1/2" },
    { NV50_VSYNC_APP, 3, 0, DDFLIP_WAIT, 3, "frame limit 1/3" },
    { NV50_VSYNC_APP, 4, 0, DDFLIP_WAIT, 4, "frame limit 1/4" },
    { NV50_VSYNC_APP, 4, 0, 0, 4, "frame limit 1/4, no DDFLIP_WAIT" },
    { NV50_VSYNC_APP, 2, 0, DDFLIP_WAIT | DDFLIP_INTERVAL3, 3, "frame limit 1/2 under DDFLIP_INTERVAL3: the larger, 3" },
    { NV50_VSYNC_APP, 3, 0, DDFLIP_WAIT | DDFLIP_INTERVAL2, 3, "frame limit 1/3 over DDFLIP_INTERVAL2: the larger, 3" },
    { NV50_VSYNC_APP, 2, 0, DDFLIP_WAIT | DDFLIP_NOVSYNC, 2, "frame limit 1/2 with DDFLIP_NOVSYNC: still 1/2" },
    { NV50_VSYNC_OFF, 2, 0, DDFLIP_WAIT, 2, "vsync off, frame limit 1/2" },
    { NV50_VSYNC_ON, 3, 0, DDFLIP_WAIT, 3, "vsync on, frame limit 1/3" },
    { NV50_VSYNC_OFF, 1, 120, DDFLIP_WAIT, 0, "vsync off, frame limit 120 fps (by time)" },
    { NV50_VSYNC_APP, 1, 90, DDFLIP_WAIT | DDFLIP_NOVSYNC, 0, "application, DDFLIP_NOVSYNC, frame limit 90 fps" },
    { NV50_VSYNC_ON, 1, 120, DDFLIP_WAIT, 1, "vsync on, frame limit 120 fps: the refresh" },
    { NV50_VSYNC_APP, 1, 45, DDFLIP_WAIT, 0, "application, frame limit 45 fps (by time over the refreshes)" },
};

static void vsync_case(LPDIRECTDRAW dd, HWND wnd, const struct vcase *c, DWORD frame_us)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    struct nv50_scanout_status_out st;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DDBLTFX fx;
    LARGE_INTEGER f, a, b;
    HRESULT hr = DD_OK, first_hr = DD_OK;
    DWORD flips = 0, still = 0, us, rate10, want10, line, t0, i, off0, off1, fps = c->fps;
    char what[240];
    BOOL ok;

    if (c->div > 1) fps = (1000000 / (frame_us * c->div) + 2) / 5 * 5;     /* 30 / 20 / 15 at 60 Hz */
    if (!set_policy(c->vsync, fps)) {
        check(FALSE, "vsync: SETTINGS_SET", GetLastError());
        return;
    }
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    if (FAILED(hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL))) {
        check(FALSE, "vsync: flip chain", hr);
        return;
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    if (FAILED(hr = IDirectDrawSurface_GetAttachedSurface(front, &caps, &back))) {
        check(FALSE, "vsync: back buffer", hr);
        goto out;
    }
    QueryPerformanceFrequency(&f);
    for (i = 0; i < 10; i++) {          /* into the rhythm */
        while ((hr = IDirectDrawSurface_Flip(front, NULL, c->flags)) == DDERR_WASSTILLDRAWING)
            ;
        if (!i) first_hr = hr;
    }
    off0 = surf_ptr(front) - fb_lin;    /* the front after an even number of flips from here */
    off1 = surf_ptr(back) - fb_lin;
    QueryPerformanceCounter(&a);
    do {
        fx_fill(&fx, (flips & 7) * 0x0841);
        IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        /* the fill done first: what holds a Flip is then the HAL's rule,
         * not the runtime finding its target busy (GetBltStatus) */
        while (IDirectDrawSurface_GetBltStatus(back, DDGBS_ISBLTDONE) == DDERR_WASSTILLDRAWING)
            ;
        while ((hr = IDirectDrawSurface_Flip(front, NULL, c->flags)) == DDERR_WASSTILLDRAWING)
            still++;
        if (FAILED(hr) && SUCCEEDED(first_hr)) first_hr = hr;
        flips++;
        QueryPerformanceCounter(&b);
    } while ((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart < 2000);
    us = (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
    rate10 = (DWORD)((__int64)flips * 10000000 / us);
    if (c->n) {
        DWORD want = (DWORD)((__int64)us / ((__int64)frame_us * c->n));     /* flips in the time measured */
        want10 = 10000000 / (frame_us * c->n);
        ok = flips + 2 + want / 25 >= want && flips <= want + 2 + want / 25;
        wsprintfA(what, "vsync %s: %lu.%lu flips a second, want %lu.%lu (refresh / %lu); %lu WASSTILLDRAWING", c->what,
                  rate10 / 10, rate10 % 10, want10 / 10, want10 % 10, c->n, still);
    } else if (fps) {
        DWORD want = (DWORD)((__int64)us * fps / 1000000);                  /* held by time */
        want10 = fps * 10;
        /* never above the limit; below it by up to a tenth: a guest that
         * loses time slices to a loaded host misses its slots (112 of 120
         * at a host load of 4 to 5), which the limit cannot make up */
        ok = flips + 2 + want / 10 >= want && flips <= want + 2 + want / 25;
        wsprintfA(what, "vsync %s: %lu.%lu flips a second, want %lu.0 (the frame limit by time); %lu WASSTILLDRAWING",
                  c->what, rate10 / 10, rate10 % 10, fps, still);
    } else {
        want10 = 15 * 10000000 / (frame_us * 10);
        ok = rate10 >= want10 && ((c->flags & DDFLIP_WAIT) || still == 0);
        wsprintfA(what, "vsync %s: %lu.%lu flips a second, want at least %lu.%lu (1.5 x refresh); %lu WASSTILLDRAWING",
                  c->what, rate10 / 10, rate10 % 10, want10 / 10, want10 % 10, still);
    }
    check(ok && SUCCEEDED(first_hr), what, first_hr);
    if (!c->n && !fps) {
        /* Known hole of latest wins, recorded, not a check: without a HAL
         * call after the last flip, its start may still wait in the HAL
         * (hal32/design.md section 7). SCANOUT_STATUS goes to the VxD
         * directly. */
        DWORD want_off = flips & 1 ? off1 : off0;
        Sleep(50);
        scan_status(&st);
        say("vsync %s: info: 50 ms after the last flip, no HAL call: start %lx, front %lx (%s)", c->what, st.base,
            want_off, st.base == want_off ? "written" : "still waiting for a HAL call: known");
    }
    /* the last start written once a HAL call comes after the take point
     * (native: the start pushed with its UPDATE, taken at the next blank) */
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 60) IDirectDraw_GetScanLine(dd, &line);
    Sleep(40);
    wsprintfA(what, "vsync %s: after the last flip and 60 ms of HAL calls the display's start is the front buffer (%lx)",
              c->what, surf_ptr(front) - fb_lin);
    check(scan_status(&st) && st.base == surf_ptr(front) - fb_lin, what, st.base);
out:
    if (back) IDirectDrawSurface_Release(back);
    IDirectDrawSurface_Release(front);
    (void)wnd;
}

static void test_vsync(LPDIRECTDRAW dd, HWND wnd)
{
    DDCAPS hal, hel;
    HRESULT hr;
    DWORD frame_us, i;
    char what[160];

    ZeroMemory(&hal, sizeof hal);
    ZeroMemory(&hel, sizeof hel);
    hal.dwSize = hel.dwSize = sizeof hal;
    hr = IDirectDraw_GetCaps(dd, &hal, &hel);
    check(SUCCEEDED(hr) && (hal.dwCaps2 & (DDCAPS2_FLIPNOVSYNC | DDCAPS2_FLIPINTERVAL)) ==
                               (DDCAPS2_FLIPNOVSYNC | DDCAPS2_FLIPINTERVAL),
          "vsync: the driver offers DDCAPS2_FLIPNOVSYNC and DDCAPS2_FLIPINTERVAL", hal.dwCaps2);
    if (!vxd_open()) {
        check(FALSE, "vsync: nv50core.vxd", GetLastError());
        return;
    }
    settings_save();
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    if (SUCCEEDED(hr)) hr = IDirectDraw_SetDisplayMode(dd, 640, 480, 16);
    check(SUCCEEDED(hr), "vsync: exclusive 640x480x16", hr);
    if (FAILED(hr)) goto out;
    settle(wnd, TRUE);
    frame_us = measure_frame_us();
    wsprintfA(what, "vsync: the display's frame on the line counter: %lu us (%lu.%lu Hz)", frame_us,
              frame_us ? 1000000 / frame_us : 0, frame_us ? 10000000 / frame_us % 10 : 0);
    check(frame_us >= 5000 && frame_us <= 50000, what, 0);
    if (frame_us >= 5000 && frame_us <= 50000)
        for (i = 0; i < sizeof vcases / sizeof vcases[0]; i++) vsync_case(dd, wnd, &vcases[i], frame_us);
    IDirectDraw_RestoreDisplayMode(dd);
out:
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    SetWindowPos(wnd, NULL, 0, 0, 1, 1, SWP_NOZORDER);
    settings_restore();
}

/* ---------------------------------------------------------- presenting Blts
 * A full-screen program that shows its frames with Blt from video memory
 * onto the screen instead of Flip (Half-Life's Direct3D renderer). With
 * vsync "on" such a Blt goes out in the vertical blank and the frame limit
 * counts it; "application" and "off" leave Blts alone, and so does a Blt
 * that covers little of the screen or comes from a windowed program
 * (hal32/design.md section 7, "A Blt that shows a frame").
 *
 * The HAL returns from a Blt onto the screen when its copy is done, so the
 * line counter read right after it says where the copy ended; less the
 * shortest copy of the same kind measured free of any wait, where it began
 * at the latest. The raster must be outside the picture there. A read that
 * lost the processor in between looks late: up to 2 % of the frames may
 * (without the wait 94 to 96 % of them do). */
struct bcase {
    DWORD vsync, fps, flags;
    DWORD n;                            /* refreshes a frame, 0 = not held for the display */
    DWORD kind;                         /* 0 the back buffer whole, 1 stretched from its quarter, 2 its 64x64 corner, 3 its lower 3/5 */
    const char *what;
};

static const struct bcase bcases[] = {
    { NV50_VSYNC_ON, 0, DDBLT_WAIT, 1, 0, "on, DDBLT_WAIT" },
    { NV50_VSYNC_ON, 0, 0, 1, 0, "on, no DDBLT_WAIT" },
    { NV50_VSYNC_ON, 0, DDBLT_WAIT, 1, 1, "on, stretched" },
    { NV50_VSYNC_ON, 0, DDBLT_WAIT, 1, 3, "on, three fifths of the screen" },
    { NV50_VSYNC_ON, 30, DDBLT_WAIT, 2, 0, "on, frame limit 30 fps" },
    { NV50_VSYNC_ON, 45, DDBLT_WAIT, 0, 0, "on, frame limit 45 fps (by time)" },
    { NV50_VSYNC_ON, 120, DDBLT_WAIT, 1, 0, "on, frame limit 120 fps: the refresh" },
    { NV50_VSYNC_ON, 0, DDBLT_WAIT, 0, 2, "on, 64x64: not held" },
    { NV50_VSYNC_APP, 0, DDBLT_WAIT, 0, 0, "application: not held" },
    { NV50_VSYNC_OFF, 0, DDBLT_WAIT, 0, 0, "off: not held" },
};

/* lines from the end of the desktop's picture to the raster, going round;
 * *blank: the lines outside the picture */
static DWORD past_picture(const struct nv50_scanout_status_out *st, DWORD *blank)
{
    DWORD end = st->pic_first + st->pic_lines;
    *blank = st->total - st->pic_lines;
    return st->line >= end ? st->line - end : st->line + st->total - end;
}

static HRESULT present_blt(LPDIRECTDRAWSURFACE front, LPDIRECTDRAWSURFACE back, DWORD kind, DWORD w, DWORD h, DWORD flags)
{
    RECT s, d;
    SetRect(&s, 0, 0, w, h);
    SetRect(&d, 0, 0, w, h);
    if (kind == 1) SetRect(&s, 0, 0, w / 2, h / 2);
    if (kind == 2) { SetRect(&s, 0, 0, 64, 64); d = s; }
    if (kind == 3) { s.top = d.top = h * 2 / 5; }
    return IDirectDrawSurface_Blt(front, &d, back, &s, flags, NULL);
}

static void show_case(LPDIRECTDRAWSURFACE front, LPDIRECTDRAWSURFACE back, const char *mode, const struct bcase *c, DWORD w, DWORD h,
                     DWORD frame_us)
{
    struct nv50_scanout_status_out st;
    LARGE_INTEGER f, a, b, t;
    DDBLTFX fx;
    HRESULT hr, first = DD_OK;
    DWORD i, us, min_us = 0xFFFFFFFF, copy_lines, frames = 0, still = 0, outside = 0, blank, past, rate10, worst = 0, want;
    char what[240];
    BOOL ok;
    QueryPerformanceFrequency(&f);
    if (!set_policy(NV50_VSYNC_OFF, 0)) {
        check(FALSE, "vsync, Blt: SETTINGS_SET", GetLastError());
        return;
    }
    Sleep(300);                         /* the HAL reads the settings at most every 250 ms */
    for (i = 0; i < 40; i++) {
        QueryPerformanceCounter(&a);
        present_blt(front, back, c->kind, w, h, DDBLT_WAIT);
        QueryPerformanceCounter(&b);
        us = (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
        if (i >= 8 && us < min_us) min_us = us;
    }
    if (!set_policy(c->vsync, c->fps) || !scan_status(&st)) {
        check(FALSE, "vsync, Blt: SETTINGS_SET", GetLastError());
        return;
    }
    copy_lines = min_us * st.total / frame_us;
    Sleep(300);
    for (i = 0; i < 10; i++) present_blt(front, back, c->kind, w, h, DDBLT_WAIT);    /* into the rhythm, past the 8 the HAL logs */
    QueryPerformanceCounter(&a);
    do {
        fx_fill(&fx, (frames & 1) ? 0x07E0 : 0xF81F);      /* green and magenta: a tear is plain on the screen */
        IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        while ((hr = present_blt(front, back, c->kind, w, h, c->flags)) == DDERR_WASSTILLDRAWING) still++;
        scan_status(&st);
        if (FAILED(hr) && SUCCEEDED(first)) first = hr;
        past = past_picture(&st, &blank);
        past = past >= copy_lines ? past - copy_lines : 0;
        if (past > blank) {
            outside++;
            if (past > worst) worst = past;
        }
        frames++;
        QueryPerformanceCounter(&t);
    } while ((t.QuadPart - a.QuadPart) * 1000 / f.QuadPart < 2000);
    us = (DWORD)((t.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
    rate10 = (DWORD)((__int64)frames * 10000000 / us);
    if (c->n) {
        want = us / (frame_us * c->n);
        ok = frames + 2 + want / 25 >= want && frames <= want + 2 + want / 25;
    } else if (c->vsync == NV50_VSYNC_ON && c->fps) {
        want = (DWORD)((__int64)us * c->fps / 1000000);
        ok = frames + 2 + want / 10 >= want && frames <= want + 2 + want / 25;
    } else {
        want = us / frame_us * 3 / 2;
        ok = frames >= want;
    }
    wsprintfA(what, "vsync, Blt %s, %s: %lu.%lu a second, %lu frames, want %s%lu; %lu WASSTILLDRAWING", mode, c->what, rate10 / 10,
              rate10 % 10, frames, c->n || c->fps ? "" : "at least ", want, still);
    check(ok && SUCCEEDED(first), what, first);
    wsprintfA(what, "vsync, Blt %s, %s: %lu of %lu copies began with the raster in the picture (the latest %lu lines past its "
              "end, %lu lines outside it; a copy takes %lu us, %lu lines)", mode, c->what, outside, frames, worst, blank, min_us,
              copy_lines);
    if (c->vsync == NV50_VSYNC_ON && c->kind != 2) check(outside * 50 <= frames, what, 0);
    else say("info: %s", what);
}

/* the presenting Blts at one mode: from a chain's back buffer, and from an
 * offscreen surface onto a primary without a chain */
static void show_mode(LPDIRECTDRAW dd, HWND wnd, DWORD w, DWORD h, DWORD bpp)
{
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DWORD frame_us, i, pass;
    HRESULT hr = IDirectDraw_SetDisplayMode(dd, w, h, bpp);
    char mode[64], what[120];
    wsprintfA(what, "vsync, Blt: exclusive %lux%lux%lu", w, h, bpp);
    check(SUCCEEDED(hr), what, hr);
    if (FAILED(hr)) return;
    settle(wnd, TRUE);
    frame_us = measure_frame_us();
    if (frame_us < 5000 || frame_us > 50000) {
        check(FALSE, "vsync, Blt: the display's frame", frame_us);
        return;
    }
    for (pass = 0; pass < 2; pass++) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS;
        sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        if (!pass) {
            sd.dwFlags |= DDSD_BACKBUFFERCOUNT;
            sd.ddsCaps.dwCaps |= DDSCAPS_FLIP | DDSCAPS_COMPLEX;
            sd.dwBackBufferCount = 1;
        }
        front = back = NULL;
        hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL);
        if (SUCCEEDED(hr) && !pass) {
            caps.dwCaps = DDSCAPS_BACKBUFFER;
            hr = IDirectDrawSurface_GetAttachedSurface(front, &caps, &back);
        } else if (SUCCEEDED(hr)) {
            ZeroMemory(&sd, sizeof sd);
            sd.dwSize = sizeof sd;
            sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
            sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
            sd.dwWidth = w;
            sd.dwHeight = h;
            hr = IDirectDraw_CreateSurface(dd, &sd, &back, NULL);
        }
        wsprintfA(mode, "%lux%lux%lu %s", w, h, bpp, pass ? "from an offscreen surface" : "from the back buffer");
        if (SUCCEEDED(hr)) {
            for (i = 0; i < (pass ? 1 : sizeof bcases / sizeof bcases[0]); i++)
                show_case(front, back, mode, &bcases[i], w, h, frame_us);
        } else {
            check(FALSE, mode, hr);
        }
        if (back) IDirectDrawSurface_Release(back);
        if (front) IDirectDrawSurface_Release(front);
    }
}

/* a windowed program under vsync "on": its Blts are not held */
static void show_windowed(LPDIRECTDRAW dd)
{
    LPDIRECTDRAWSURFACE prim = NULL, off = NULL;
    LARGE_INTEGER f, a, b;
    DDSURFACEDESC sd;
    HRESULT hr;
    DWORD i, us, w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    char what[160];
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL);
    if (SUCCEEDED(hr)) {
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
        sd.dwWidth = w;
        sd.dwHeight = h;
        hr = IDirectDraw_CreateSurface(dd, &sd, &off, NULL);
    }
    if (SUCCEEDED(hr)) hr = IDirectDrawSurface_Blt(off, NULL, prim, NULL, DDBLT_WAIT, NULL);    /* the desktop onto itself */
    if (SUCCEEDED(hr) && set_policy(NV50_VSYNC_ON, 0)) {
        Sleep(300);
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        for (i = 0; i < 60 && SUCCEEDED(hr); i++) hr = IDirectDrawSurface_Blt(prim, NULL, off, NULL, DDBLT_WAIT, NULL);
        QueryPerformanceCounter(&b);
        us = (DWORD)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
        wsprintfA(what, "vsync, Blt windowed, on: 60 whole-screen Blts in %lu us, want below 600000 (not held)", us);
        check(SUCCEEDED(hr) && us < 600000, what, hr);
    } else {
        check(FALSE, "vsync, Blt windowed: surfaces", hr);
    }
    if (off) IDirectDrawSurface_Release(off);
    if (prim) IDirectDrawSurface_Release(prim);
}

static void test_vsync_blt(LPDIRECTDRAW dd, HWND wnd)
{
    HRESULT hr;
    if (!vxd_open()) {
        check(FALSE, "vsync, Blt: nv50core.vxd", GetLastError());
        return;
    }
    settings_save();
    show_windowed(dd);
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    check(SUCCEEDED(hr), "vsync, Blt: exclusive", hr);
    if (SUCCEEDED(hr)) {
        show_mode(dd, wnd, 640, 480, 16);
        show_mode(dd, wnd, 1024, 768, 16);
        show_mode(dd, wnd, 1024, 768, 32);
        IDirectDraw_RestoreDisplayMode(dd);
    }
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    SetWindowPos(wnd, NULL, 0, 0, 1, 1, SWP_NOZORDER);
    settings_restore();
}

/* ---------------------------------------------------------------- background
 * A windowed program that goes on while a full-screen DOS program has the
 * display (alone as "ddtest background"; the DOS program is the tester's,
 * docs/testing.md 3.2.1). BG_N surfaces of 512x512 fill the video memory
 * after the desktop, which is what a DOS game's VBE mode clears. For
 * BG_MS every surface in turn is, while it is not lost, blitted into the
 * window and read back: bytes that changed under a surface DirectDraw does
 * not call lost are a failure, and so is a call that fails for another
 * reason than the loss or DDERR_SURFACEBUSY, DirectDraw's answer while the
 * desktop is away. A lost one is restored as soon as that works,
 * filled again and checked from then on. */
#define BG_N 12
#define BG_MS 60000u

static DWORD bg_wrong(LPDIRECTDRAWSURFACE s, DWORD seed, HRESULT *hr)   /* every 31st row: reads of video memory are slow */
{
    DDSURFACEDESC sd;
    DWORD x, y, row, bad = 0;
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    *hr = IDirectDrawSurface_Lock(s, NULL, &sd, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (FAILED(*hr)) return 0;
    row = sd.dwWidth * (sd.ddpfPixelFormat.dwRGBBitCount / 8);
    for (y = 0; y < sd.dwHeight; y += 31) {
        const BYTE *p = (const BYTE *)sd.lpSurface + y * sd.lPitch;
        for (x = 0; x < row; x++)
            if (p[x] != byte_at(x, y, seed)) bad++;
    }
    IDirectDrawSurface_Unlock(s, NULL);
    return bad;
}

static void test_background(LPDIRECTDRAW dd, HWND wnd)
{
    LPDIRECTDRAWSURFACE prim = NULL, s[BG_N];
    LPDIRECTDRAWCLIPPER clip = NULL;
    DDSURFACEDESC sd;
    DWORD i, t0, n = 0, blts = 0, looks = 0, losses = 0, back = 0, wrong = 0, refused = 0, busy = 0, other = 0, lo = ~0u, hi = 0;
    BOOL lost[BG_N], all = TRUE;
    HRESULT hr, first = 0;
    RECT r = { 300, 200, 556, 456 };

    ZeroMemory(s, sizeof s);
    ZeroMemory(lost, sizeof lost);
    SetWindowPos(wnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_SHOWWINDOW);
    settle(wnd, FALSE);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL);
    check(SUCCEEDED(hr), "background: the primary", hr);
    if (FAILED(hr)) return;
    hr = IDirectDraw_CreateClipper(dd, 0, &clip, NULL);
    if (SUCCEEDED(hr)) hr = IDirectDrawClipper_SetHWnd(clip, 0, wnd);
    if (SUCCEEDED(hr)) hr = IDirectDrawSurface_SetClipper(prim, clip);
    check(SUCCEEDED(hr), "background: the window's clipper", hr);
    for (i = 0; i < BG_N; i++) {
        hr = make_surface(dd, 512, 512, 0, &s[i]);
        if (FAILED(hr)) { all = FALSE; first = hr; continue; }
        bytes(s[i], i * 17 + 1, TRUE, &sd, &hr);
        if ((DWORD)surf_ptr(s[i]) - fb_lin < lo) lo = (DWORD)surf_ptr(s[i]) - fb_lin;
        if ((DWORD)surf_ptr(s[i]) - fb_lin > hi) hi = (DWORD)surf_ptr(s[i]) - fb_lin;
    }
    check(all, "background: the surfaces", first);
    say("background: %d surfaces at VRAM %lx to %lx; start the DOS program now, %lu s", BG_N, lo, hi + 512 * 512, BG_MS / 1000);
    first = 0;
    for (t0 = GetTickCount(); GetTickCount() - t0 < BG_MS; n++) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        i = n % BG_N;
        if (s[i]) {
            if (IDirectDrawSurface_IsLost(prim) == DDERR_SURFACELOST) IDirectDrawSurface_Restore(prim);
            if (IDirectDrawSurface_IsLost(s[i]) == DDERR_SURFACELOST) {
                if (!lost[i]) {
                    lost[i] = TRUE;
                    if (!losses++) say("background: %lu ms: the first surface is lost", GetTickCount() - t0);
                }
                hr = IDirectDrawSurface_Restore(s[i]);
                if (SUCCEEDED(hr)) bytes(s[i], i * 17 + 1, TRUE, &sd, &hr);
                if (SUCCEEDED(hr)) {
                    lost[i] = FALSE;
                    if (!back++) say("background: %lu ms: the first surface is restored", GetTickCount() - t0);
                } else refused++;
            } else {
                DWORD bad = bg_wrong(s[i], i * 17 + 1, &hr);
                if (SUCCEEDED(hr)) looks++;
                if (bad && !wrong++) say("background: %lu ms: surface %lu, not lost, has %lu wrong bytes", GetTickCount() - t0, i, bad);
                if (SUCCEEDED(hr)) hr = IDirectDrawSurface_Blt(prim, &r, s[i], NULL, DDBLT_WAIT, NULL);
                if (SUCCEEDED(hr)) blts++;
                else if (hr == DDERR_SURFACEBUSY) busy++;
                else if (hr != DDERR_SURFACELOST && !other++) first = hr;
            }
        }
        Sleep(10);
    }
    say("background: %lu Blts, %lu looks; busy %lu times, lost %lu, restored %lu, Restore refused %lu times", blts, looks, busy, losses, back, refused);
    check(wrong == 0, "background: no surface changed without being lost", 0);
    check(other == 0, "background: no call failed but for the loss or the display being away", first);
    check(losses != 0, "background: a DOS program took the display", 0);
    for (i = 0, all = TRUE; i < BG_N; i++)
        if (!s[i] || lost[i] || bg_wrong(s[i], i * 17 + 1, &hr) || FAILED(hr)) all = FALSE;
    check(all, "background: at the end every surface is there and right", 0);
    for (i = 0; i < BG_N; i++) if (s[i]) IDirectDrawSurface_Release(s[i]);
    if (clip) IDirectDrawClipper_Release(clip);
    IDirectDrawSurface_Release(prim);
    SetWindowPos(wnd, NULL, 0, 0, 1, 1, SWP_NOZORDER);
}

/* ---------------------------------------------------------------- exclkill
 * A full-screen DirectDraw program killed (docs/ddi/runtime.md section 2,
 * "DDHELP cleans up after a killed full-screen DirectDraw application").
 * A child ddtest ("exclkill-child") takes exclusive mode, sets
 * 640x480x16, makes a flip chain with one back buffer, fills both and flips
 * once, so that the display shows the chain's second buffer, and waits
 * with its messages pumped. The parent reads the display's start, ends the
 * child with a plain TerminateProcess (no WM_CLOSE, no mode restore, as
 * Windows' End Task of a hung game does), and checks that within 5 s the
 * display shows the desktop's base again (DDHELP's cleanup through the
 * HAL). Then a second child ("exclkill-second") does what a second start of
 * the game does, every HRESULT logged before the next call, and gets
 * 30 s. At the end the parent puts the desktop's mode back
 * (ChangeDisplaySettings(NULL, 0), as rcremote kill does) and checks it.
 * The mode after the kill and the second start are information: the
 * runtime's part (docs/ddi/runtime.md section 2). */
#define EXCL_EV "w98nv50.ddtest.exclkill"

static void screen_mode(DWORD *w, DWORD *h, DWORD *bpp)
{
    HDC dc = GetDC(NULL);
    *w = (DWORD)GetDeviceCaps(dc, HORZRES);
    *h = (DWORD)GetDeviceCaps(dc, VERTRES);
    *bpp = (DWORD)GetDeviceCaps(dc, BITSPIXEL) * (DWORD)GetDeviceCaps(dc, PLANES);
    ReleaseDC(NULL, dc);
}

static void excl_pump_forever(void)
{
    MSG m;
    for (;;) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(20);
    }
}

static void exclkill_child(HWND wnd)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE front = NULL, back = NULL;
    struct nv50_scanout_status_out st;
    HANDLE ev = OpenEventA(EVENT_MODIFY_STATE, FALSE, EXCL_EV);
    DDSURFACEDESC sd;
    DDSCAPS caps;
    DDBLTFX fx;
    HRESULT hr;
    if (FAILED(hr = DirectDrawCreate(NULL, &dd, NULL))) {
        say("exclkill child: DirectDrawCreate %08lx", hr);
        ExitProcess(1);
    }
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    say("exclkill child (pid %08lx): SetCooperativeLevel(EXCLUSIVE | FULLSCREEN) %08lx", GetCurrentProcessId(), hr);
    hr = IDirectDraw_SetDisplayMode(dd, 640, 480, 16);
    say("exclkill child: SetDisplayMode 640x480x16 %08lx", hr);
    settle(wnd, TRUE);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL);
    say("exclkill child: a flip chain with one back buffer %08lx", hr);
    if (FAILED(hr)) ExitProcess(2);
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    if (FAILED(hr = IDirectDrawSurface_GetAttachedSurface(front, &caps, &back))) ExitProcess(3);
    ZeroMemory(&fx, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x001F;            /* the front blue, the back red: the red one goes on display */
    IDirectDrawSurface_Blt(front, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    fx.dwFillColor = 0xF800;
    IDirectDrawSurface_Blt(back, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    Sleep(100);
    scan_status(&st);
    say("exclkill child: Flip %08lx: the display at %lx, the chain's front (the red buffer) at %lx; waiting to be killed",
        hr, st.base, surf_ptr(front) - fb_lin);
    if (ev) SetEvent(ev);
    excl_pump_forever();
}

/* a second start: each call logged before the next, so that a hang shows
 * where; the exit code is the number of the first call that failed, 0 all
 * worked */
static void exclkill_second(HWND wnd)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE front = NULL;
    DDSURFACEDESC sd;
    HRESULT hr;
    say("exclkill second (pid %08lx): DirectDrawCreate ...", GetCurrentProcessId());
    hr = DirectDrawCreate(NULL, &dd, NULL);
    say("exclkill second: DirectDrawCreate %08lx; SetCooperativeLevel(EXCLUSIVE | FULLSCREEN) ...", hr);
    if (FAILED(hr)) ExitProcess(1);
    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    say("exclkill second: SetCooperativeLevel %08lx; SetDisplayMode 640x480x16 ...", hr);
    if (FAILED(hr)) ExitProcess(2);
    hr = IDirectDraw_SetDisplayMode(dd, 640, 480, 16);
    say("exclkill second: SetDisplayMode %08lx; CreateSurface (a flip chain) ...", hr);
    if (FAILED(hr)) ExitProcess(3);
    settle(wnd, TRUE);
    ZeroMemory(&sd, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    sd.dwBackBufferCount = 1;
    hr = IDirectDraw_CreateSurface(dd, &sd, &front, NULL);
    say("exclkill second: CreateSurface %08lx; Flip ...", hr);
    if (FAILED(hr)) ExitProcess(4);
    hr = IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT);
    say("exclkill second: Flip %08lx; Release, RestoreDisplayMode ...", hr);
    IDirectDrawSurface_Release(front);
    if (FAILED(hr)) ExitProcess(5);
    hr = IDirectDraw_RestoreDisplayMode(dd);
    say("exclkill second: RestoreDisplayMode %08lx; SetCooperativeLevel(NORMAL), Release ...", hr);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    IDirectDraw_Release(dd);
    say("exclkill second: done");
    ExitProcess(FAILED(hr) ? 6 : 0);
}

static BOOL excl_spawn(const char *arg, PROCESS_INFORMATION *pi)
{
    char self[MAX_PATH], cmd[MAX_PATH + 32];
    STARTUPINFOA si;
    GetModuleFileNameA(NULL, self, sizeof self);
    wsprintfA(cmd, "\"%s\" %s", self, arg);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    return CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, pi);
}

static void test_exclkill(void)
{
    PROCESS_INFORMATION pi;
    struct nv50_scanout_status_out st;
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, EXCL_EV);
    DWORD w0, h0, b0, w1, h1, b1, base = desktop_offset(), t0, code, shown;
    char what[300];
    screen_mode(&w0, &h0, &b0);
    say("exclkill: the desktop %lux%lux%lu, its base in VRAM %lx", w0, h0, b0, base);
    ResetEvent(ev);
    if (!excl_spawn("exclkill-child", &pi)) {
        check(FALSE, "exclkill: CreateProcess of ddtest itself", (HRESULT)GetLastError());
        return;
    }
    if (WaitForSingleObject(ev, 30000) != WAIT_OBJECT_0) {
        check(FALSE, "exclkill: the child flipped within 30 s", 0);
        TerminateProcess(pi.hProcess, 98);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return;
    }
    Sleep(3000);                        /* the chain on display long enough for a capture */
    scan_status(&st);
    shown = st.base;
    check(shown != base, "exclkill: the child's flip chain is on display (not the desktop's base)", (HRESULT)shown);
    t0 = GetTickCount();
    TerminateProcess(pi.hProcess, 99);
    WaitForSingleObject(pi.hProcess, 10000);
    code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    say("exclkill: the child terminated (exit code %lu) %lu ms after TerminateProcess", code, GetTickCount() - t0);
    t0 = GetTickCount();
    do {
        Sleep(100);
        scan_status(&st);
    } while (st.base != base && GetTickCount() - t0 < 5000);
    wsprintfA(what, "exclkill: after the kill the display shows %lx (the desktop's base %lx, the dead chain's buffer %lx), "
              "%lu ms after the child's end", st.base, base, shown, GetTickCount() - t0);
    check(st.base == base, what, 0);
    screen_mode(&w1, &h1, &b1);
    say("info: exclkill: the desktop's mode after the kill %lux%lux%lu (before %lux%lux%lu)", w1, h1, b1, w0, h0, b0);
    if (!excl_spawn("exclkill-second", &pi)) {
        check(FALSE, "exclkill: CreateProcess of the second child", (HRESULT)GetLastError());
    } else {
        t0 = GetTickCount();
        if (WaitForSingleObject(pi.hProcess, 30000) != WAIT_OBJECT_0) {
            say("info: exclkill: the second start did not end within 30 s (its last line says where it stopped); "
                "terminated");
            TerminateProcess(pi.hProcess, 97);
            WaitForSingleObject(pi.hProcess, 10000);
        } else {
            code = 0;
            GetExitCodeProcess(pi.hProcess, &code);
            say("info: exclkill: the second start ended after %lu ms, exit code %lu (0: every call worked, else the "
                "number of the first that failed)", GetTickCount() - t0, code);
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    screen_mode(&w1, &h1, &b1);
    if (w1 != w0 || h1 != h0 || b1 != b0) {
        LONG r = ChangeDisplaySettingsA(NULL, 0);
        say("exclkill: the desktop's mode put back (ChangeDisplaySettings(NULL, 0) %ld)", r);
        Sleep(1000);
        screen_mode(&w1, &h1, &b1);
    }
    wsprintfA(what, "exclkill: the desktop at its mode again: %lux%lux%lu", w1, h1, b1);
    check(w1 == w0 && h1 == h0 && b1 == b0, what, 0);
    scan_status(&st);
    wsprintfA(what, "exclkill: the display shows the desktop's base %lx again (%lx)", base, st.base);
    check(st.base == desktop_offset(), what, 0);
    CloseHandle(ev);
}

static void test_modes(LPDIRECTDRAW dd, HWND wnd)
{
    static const DWORD depths[3] = { 8, 16, 32 };
    HRESULT hr;
    int i;
    char what[160];

    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    check(SUCCEEDED(hr), "modes: exclusive full screen", hr);
    if (FAILED(hr)) return;
    for (i = 0; i < 3; i++) {
        LPDIRECTDRAWSURFACE prim = NULL, s = NULL;
        DDSURFACEDESC sd, pd;
        RECT r;
        DWORD bad, y, x, row;
        hr = IDirectDraw_SetDisplayMode(dd, 640, 480, depths[i]);
        wsprintfA(what, "modes: SetDisplayMode 640x480x%lu", depths[i]);
        check(SUCCEEDED(hr), what, hr);
        if (FAILED(hr)) continue;
        settle(wnd, TRUE);
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS;
        sd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        hr = IDirectDraw_CreateSurface(dd, &sd, &prim, NULL);
        if (FAILED(hr)) {
            check(FALSE, "modes: create the primary", hr);
            continue;
        }
        surface_rw(dd, 640, 480, 0);
        hr = make_surface(dd, 160, 120, 0, &s);
        if (SUCCEEDED(hr)) {
            bytes(s, 77, TRUE, &sd, &hr);
            SetRect(&r, 200, 100, 360, 220);
            hr = IDirectDrawSurface_Blt(prim, &r, s, NULL, DDBLT_WAIT, NULL);
            ZeroMemory(&pd, sizeof pd);
            pd.dwSize = sizeof pd;
            bad = 0;
            if (SUCCEEDED(hr) && SUCCEEDED(IDirectDrawSurface_Lock(prim, NULL, &pd, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) {
                row = 160 * (depths[i] / 8);
                for (y = 0; y < 120; y++) {
                    const BYTE *p = (const BYTE *)pd.lpSurface + (100 + y) * pd.lPitch + 200 * (depths[i] / 8);
                    for (x = 0; x < row; x++)
                        if (p[x] != byte_at(x, y, 77)) bad++;
                }
                IDirectDrawSurface_Unlock(prim, NULL);
            } else {
                bad = 0xFFFFFFFF;
            }
            wsprintfA(what, "modes: %lu bpp, surface blitted to the primary (pitch %ld, %lu bpp): %lu wrong bytes",
                      depths[i], pd.lPitch, pd.ddpfPixelFormat.dwRGBBitCount, bad);
            check(bad == 0 && pd.ddpfPixelFormat.dwRGBBitCount == depths[i], what, hr);
            IDirectDrawSurface_Release(s);
        } else {
            check(FALSE, "modes: create a surface in the primary's format", hr);
        }
        if (depths[i] == 8) test_palette(dd, prim);
        IDirectDrawSurface_Release(prim);
        test_primary_source(dd);
        test_bltcheck(dd);
        test_flip(dd, depths[i], 1);
        if (depths[i] == 32) test_flip(dd, depths[i], 2);
    }
    hr = IDirectDraw_RestoreDisplayMode(dd);
    check(SUCCEEDED(hr), "modes: RestoreDisplayMode", hr);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    SetWindowPos(wnd, NULL, 0, 0, 1, 1, SWP_NOZORDER);
}

/* the command line ends with s (case-insensitive; never reads before it) */
static BOOL ends_with(const char *s)
{
    const char *c = GetCommandLineA();
    int n = lstrlenA(c), k = lstrlenA(s);
    return n >= k && lstrcmpiA(c + n - k, s) == 0;
}

void __stdcall start(void)
{
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAW2 dd2 = NULL;
    DDCAPS hal, hel;
    HRESULT hr;
    WNDCLASSA wc;
    HWND wnd;
    char what[200];
    BOOL desktop_only = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 7, "desktop") == 0;
    BOOL fliptrace = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 9, "fliptrace") == 0;
    BOOL flip3_ = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "flip3") == 0;
    BOOL palonly = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 3, "pal") == 0;
    BOOL ddex1 = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "ddex1") == 0;
    BOOL latch = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "latch") == 0;
    BOOL latch2 = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "latch2") == 0;
    BOOL latch3 = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "latch3") == 0;
    BOOL band = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "band") == 0;
    BOOL rate = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 4, "rate") == 0;
    BOOL vsync = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "vsync") == 0;
    BOOL gdi16 = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "gdi16") == 0;
    BOOL reclaim = ends_with("reclaim"), rcl_exit = ends_with("reclaim-exit"), rcl_kill = ends_with("reclaim-kill");
    BOOL exclkill = ends_with("exclkill"), excl_child = ends_with("exclkill-child"), excl_second = ends_with("exclkill-second");
    BOOL vlook = lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "vlook8") == 0;
    DWORD look_bpp = vlook ? 8 : lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 5, "look8") == 0    ? 8
                     : lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "look16") == 0 ? 16
                     : lstrcmpiA(GetCommandLineA() + lstrlenA(GetCommandLineA()) - 6, "look32") == 0 ? 32
                                                                                                     : 0;

    DWORD fa[5];
    int flipat = flipat_args(fa);

    if (rcl_exit || rcl_kill) reclaim_child(rcl_kill);    /* does not return */
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ddtest";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    wnd = CreateWindowExA(WS_EX_TOPMOST, "ddtest", "ddtest", WS_POPUP | WS_VISIBLE, 0, 0, 1, 1, NULL, NULL,
                          wc.hInstance, NULL);
    if (excl_child) exclkill_child(wnd);       /* do not return */
    if (excl_second) exclkill_second(wnd);
    if (exclkill) {
        test_exclkill();
        goto out_nodd;
    }

    hr = DirectDrawCreate(NULL, &dd, NULL);
    check(SUCCEEDED(hr), "DirectDrawCreate", hr);
    if (FAILED(hr)) goto out;
    IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2);

    ZeroMemory(&hal, sizeof hal);
    ZeroMemory(&hel, sizeof hel);
    hal.dwSize = hel.dwSize = sizeof hal;
    hr = IDirectDraw_GetCaps(dd, &hal, &hel);
    wsprintfA(what, "GetCaps: driver dwCaps %08lx dwCaps2 %08lx ddsCaps %08lx vidmem %lu KB; HEL dwCaps %08lx",
              hal.dwCaps, hal.dwCaps2, hal.ddsCaps.dwCaps, hal.dwVidMemTotal >> 10, hel.dwCaps);
    check(SUCCEEDED(hr), what, hr);

    hr = IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    check(SUCCEEDED(hr), "SetCooperativeLevel(NORMAL)", hr);

    if (flipat) {
        if (flipat < 0) {
            check(FALSE, "flipat: usage: ddtest flipat W H [BPP [BACKS [HOLD]]] (BPP 8, 16 or 32, default 32; BACKS 1-5, "
                  "default 1; HOLD seconds on the last buffer, default 0)", 0);
            goto out;
        }
        /* the flip checks assume the default vsync and frame limit (T3) */
        settings_save();
        if (have_saved && !set_policy(NV50_VSYNC_APP, 0)) check(FALSE, "settings: vsync application, no frame limit", 0);
        flip_at(dd, wnd, fa[0], fa[1], fa[2], fa[3], fa[4]);
        goto out;
    }
    if (fliptrace) {
        flip_trace(dd, wnd);
        goto out;
    }
    if (flip3_) {
        flip3(dd, wnd);
        goto out;
    }
    if (latch || latch2 || latch3) {
        vxd_open();
        if (latch3) latch_probe(dd, wnd, latch_cases3, 8, 1024, 768);
        else if (latch2) latch_probe(dd, wnd, latch_cases2, 8, 640, 480);
        else latch_probe(dd, wnd, latch_cases1, 6, 640, 480);
        goto out;
    }
    if (band) {
        vxd_open();
        band_probe(dd, wnd);
        goto out;
    }
    if (rate) {
        vxd_open();
        flip_rate(dd, wnd);
        goto out;
    }
    if (vsync) {
        test_vsync(dd, wnd);
        test_vsync_blt(dd, wnd);
        goto out;
    }
    if (ends_with("vsyncblt")) {
        test_vsync_blt(dd, wnd);
        goto out;
    }
    if (ends_with("background")) {
        vxd_open();
        test_background(dd, wnd);
        goto out;
    }
    if (reclaim) {
        test_reclaim(dd2);
        goto out;
    }
    if (ends_with("many") || ends_with("many full")) {
        test_many(dd, dd2, ends_with("full"));
        goto out;
    }
    if (gdi16) {
        LPDIRECTDRAWSURFACE prim = NULL;
        DDSURFACEDESC psd;
        ZeroMemory(&psd, sizeof psd);
        psd.dwSize = sizeof psd;
        psd.dwFlags = DDSD_CAPS;
        psd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        hr = IDirectDraw_CreateSurface(dd, &psd, &prim, NULL);
        check(SUCCEEDED(hr), "gdi16: create the primary", hr);
        if (SUCCEEDED(hr)) {
            ZeroMemory(&psd, sizeof psd);
            psd.dwSize = sizeof psd;
            IDirectDrawSurface_GetSurfaceDesc(prim, &psd);
            if (psd.ddpfPixelFormat.dwRGBBitCount == 16) gdi16_calibrate(prim);
            else check(FALSE, "gdi16: the desktop is not at 16 bpp", 0);
            IDirectDrawSurface_Release(prim);
        }
        goto out;
    }
    if (look_bpp) {
        look(dd, wnd, look_bpp, vlook);
        goto out;
    }
    if (ddex1) {
        ddex1_like(dd, wnd);
        goto out;
    }
    if (palonly) {
        LPDIRECTDRAWSURFACE prim = NULL;
        DDSURFACEDESC psd;
        IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
        IDirectDraw_SetDisplayMode(dd, 640, 480, 8);
        settle(wnd, TRUE);
        ZeroMemory(&psd, sizeof psd);
        psd.dwSize = sizeof psd;
        psd.dwFlags = DDSD_CAPS;
        psd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        if (SUCCEEDED(IDirectDraw_CreateSurface(dd, &psd, &prim, NULL))) {
            test_palette(dd, prim);
            IDirectDrawSurface_Release(prim);
        }
        IDirectDraw_RestoreDisplayMode(dd);
        IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
        goto out;
    }
    test_primary(dd);
    test_surfaces(dd, dd2);
    if (!desktop_only) test_many(dd, dd2, FALSE);
    if (!desktop_only) test_reclaim(dd2);
    if (!desktop_only) {
        /* the flip checks assume the default vsync and frame limit (T3) */
        settings_save();
        if (have_saved && !set_policy(NV50_VSYNC_APP, 0)) check(FALSE, "settings: vsync application, no frame limit", 0);
        test_modes(dd, wnd);
        test_vsync(dd, wnd);
        test_vsync_blt(dd, wnd);
    }
out:
    settings_restore();
    if (dd2) IDirectDraw2_Release(dd2);
    if (dd) IDirectDraw_Release(dd);
out_nodd:
    say("done, %d failure(s)", fails);
    DestroyWindow(wnd);
    InvalidateRect(NULL, NULL, TRUE);
    ExitProcess(fails ? 1 : 0);
}
