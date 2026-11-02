/*
 * ddtest.c - checks of nv50hal.dll, the DirectDraw HAL (hal32/README.md).
 *
 *   ddtest          everything below
 *   ddtest desktop  H0 + H1 in the current desktop mode only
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
 * Modes: exclusive full screen, SetDisplayMode 640x480 at 8/16/32 bpp (the
 *   hand-off's DDCREATEDRIVEROBJECT again), in each the primary and an
 *   offscreen surface written, blitted and compared through Lock, and the
 *   bltcheck.
 *
 * Every check prints one "ddtest: ..." line to port 0xE9 (QEMU debugcon,
 * ~/win98/debugcon.log); failures contain "FAIL". The last line counts
 * them. Nothing on disk.
 */
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>

static int fails;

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
    e9("ddtest: ");
    e9(buf);
    e9("\r\n");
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
            IDirectDrawSurface_SetClipper(vb, NULL);
            IDirectDrawSurface_SetClipper(sb, NULL);
        } else {
            check(FALSE, "bltcheck: clip list", hr);
        }
        IDirectDrawClipper_Release(clip);
    }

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
    if (sd.ddpfPixelFormat.dwRGBBitCount >= 16) {
        dc = GetDC(NULL);
        for (y = 0; y < N; y += 3)
            for (x = 0; x < N; x += 3) {
                COLORREF want, got;
                pattern(x, y, sd.ddpfPixelFormat.dwRGBBitCount, &want);
                got = GetPixel(dc, X0 + x, Y0 + y) & 0xFFFFFF;
                checked++;
                if (got != want) {
                    if (!bad) say("pixel %d,%d: GDI reads %06lx, written %06lx", X0 + x, Y0 + y, got, want);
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
            pattern(x + 5, y + 9, bpp, &want);
            got = GetPixel(dc, X0 + x, Y0 + y) & 0xFFFFFF;
            checked++;
            if (got != want) bad++;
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
        IDirectDrawSurface_Release(prim);
        test_primary_source(dd);
        test_bltcheck(dd);
    }
    hr = IDirectDraw_RestoreDisplayMode(dd);
    check(SUCCEEDED(hr), "modes: RestoreDisplayMode", hr);
    IDirectDraw_SetCooperativeLevel(dd, wnd, DDSCL_NORMAL);
    SetWindowPos(wnd, NULL, 0, 0, 1, 1, SWP_NOZORDER);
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

    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ddtest";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    wnd = CreateWindowExA(WS_EX_TOPMOST, "ddtest", "ddtest", WS_POPUP | WS_VISIBLE, 0, 0, 1, 1, NULL, NULL,
                          wc.hInstance, NULL);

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

    test_primary(dd);
    test_surfaces(dd, dd2);
    if (!desktop_only) test_modes(dd, wnd);
out:
    if (dd2) IDirectDraw2_Release(dd2);
    if (dd) IDirectDraw_Release(dd);
    say("done, %d failure(s)", fails);
    DestroyWindow(wnd);
    InvalidateRect(NULL, NULL, TRUE);
    ExitProcess(fails ? 1 : 0);
}
