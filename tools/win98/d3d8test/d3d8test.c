/*
 * d3d8test.c - checks of nv50hal.dll's DX8 path (hal32/README.md D7).
 *
 * A DX8 HAL device (windowed, hardware vertex processing) draws into a
 * lockable render target with a D16 depth buffer; the target is read back
 * and compared with what the scene must give, computed on the CPU. The
 * scenes are built so that the expectation is exact: axis-aligned
 * rectangles on pixel edges in flat colours (D3D's fill rule makes their
 * coverage exact), and textures sampled at texel centres.
 *
 * What it covers is what D7 adds over the DX7 path (d3dtest): the
 * GetDriverInfo2 caps and format list as an application sees them
 * (GetDeviceCaps, CheckDeviceFormat), and the DX8 tokens: vertices from
 * user memory (DrawPrimitiveUP: SETSTREAMSOURCEUM + DRAWPRIMITIVE), from a
 * vertex buffer at an offset (SETSTREAMSOURCE), indexed with 16- and
 * 32-bit index buffers, a base vertex index and a minimum index
 * (SETINDICES + DRAWINDEXEDPRIMITIVE), DrawIndexedPrimitiveUP, every
 * primitive type, untransformed vertices through SetTransform and through
 * MultiplyTransform, the blend operations (D3DPMISCCAPS_BLENDOP), the
 * colour write mask (D3DPMISCCAPS_COLORWRITEENABLE), and the DX8 filter
 * numbers (D3DTEXF_*) for magnification and the mip filter. Vertex
 * declarations (fixed-function vertex shaders) over several streams, with
 * SKIP, a second texture-coordinate set and normals on their own stream.
 * State blocks (recorded, applied, captured, D3DSBT_ALL).
 *
 * Every check prints one "d3d8test: ..." line to port 0xE9 (QEMU
 * debugcon, ~/win98/debugcon.log); failures contain "FAIL". The last line
 * counts them. Nothing on disk.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d8.h>

#define W 128
#define H 128

static int fails;
static IDirect3D8 *g_d3d;
static IDirect3DDevice8 *g_dev;
static IDirect3DSurface8 *g_rt, *g_z;
static D3DFORMAT g_fmt;
static DWORD g_bpp;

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
    e9("d3d8test: ");
    e9(buf);
    e9("\r\n");
}

static void check(BOOL ok, const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (!ok) fails++;
    say("%s %s", ok ? "ok  " : "FAIL", buf);
}

/* ------------------------------------------------------------ images */

/* no C runtime: GCC turns zeroing loops into memset calls */
void *memset(void *d, int c, unsigned int n)
{
    volatile BYTE *p = (volatile BYTE *)d;
    while (n--) *p++ = (BYTE)c;
    return d;
}

static DWORD want[H][W];                /* the expected image, X8R8G8B8 */
static BYTE anyok[H][W];                /* 1: any colour is right (on a sampling boundary) */

static void want_fill(DWORD c)
{
    int x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) { want[y][x] = c; anyok[y][x] = 0; }
}

static void want_rect(int x0, int y0, int x1, int y1, DWORD c)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) want[y][x] = c;
}

/* the target's pixel as X8R8G8B8 (16 bpp: widened, low bits copied) */
static DWORD widen(DWORD p)
{
    DWORD r, g, b;
    if (g_bpp == 32) return p & 0x00FFFFFF;
    r = (p >> 11) & 31; g = (p >> 5) & 63; b = p & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
}

static DWORD narrow(DWORD c)            /* what the target can hold of c, widened again */
{
    if (g_bpp == 32) return c & 0x00FFFFFF;
    return widen(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static int chan_diff(DWORD a, DWORD b)
{
    int d = 0, s;
    for (s = 0; s < 24; s += 8) {
        int x = (int)((a >> s) & 0xFF) - (int)((b >> s) & 0xFF);
        if (x < 0) x = -x;
        if (x > d) d = x;
    }
    return d;
}

/* compare the target with want[]; tol: per-channel difference allowed */
static void compare(const char *what, int tol)
{
    D3DLOCKED_RECT lr;
    int x, y, bad = 0, bx = 0, by = 0;
    DWORD got0 = 0, want0 = 0;
    HRESULT hr = IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY);
    if (FAILED(hr)) {
        check(FALSE, "%s: LockRect of the target failed (%08lx)", what, hr);
        return;
    }
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            const BYTE *p = (const BYTE *)lr.pBits + y * lr.Pitch + x * (g_bpp / 8);
            DWORD got = widen(g_bpp == 16 ? *(const WORD *)p : *(const DWORD *)p), w = narrow(want[y][x]);
            if (!anyok[y][x] && chan_diff(got, w) > tol) {
                if (!bad) { bx = x; by = y; got0 = got; want0 = w; }
                if (bad < 8) say("     %s: %d,%d is %06lx, want %06lx", what, x, y, got, w);
                bad++;
            }
        }
    IDirect3DSurface8_UnlockRect(g_rt);
    if (bad) check(FALSE, "%s: %d pixels wrong, first at %d,%d: %06lx, want %06lx", what, bad, bx, by, got0, want0);
    else check(TRUE, "%s", what);
}

/* ------------------------------------------------------------ device */

static void base_state(void)
{
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_BLENDOP, D3DBLENDOP_ADD);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_COLORWRITEENABLE, 0xF);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void clear(DWORD c)
{
    IDirect3DDevice8_Clear(g_dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, c, 1.0f, 0);
    want_fill(c);
}

static BOOL begin(void) { return SUCCEEDED(IDirect3DDevice8_BeginScene(g_dev)); }
static void end(void) { IDirect3DDevice8_EndScene(g_dev); }

/* ------------------------------------------------------------ vertices */

typedef struct { float x, y, z, rhw; DWORD c; } TLV;
#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
typedef struct { float x, y, z; DWORD c; } LV;
#define LV_FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE)
typedef struct { float x, y, z, rhw; DWORD c; float u, v; } TTLV;
#define TTLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)

static TLV tv(float x, float y, DWORD c)
{
    TLV v;
    v.x = x; v.y = y; v.z = 0.5f; v.rhw = 1.0f; v.c = c;
    return v;
}

/* a rectangle as 6 list vertices, 4 strip vertices or 4 fan vertices
 * (the fan in corner order) */
static void rect_list(TLV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = tv((float)x0, (float)y0, c); v[1] = tv((float)x1, (float)y0, c); v[2] = tv((float)x0, (float)y1, c);
    v[3] = tv((float)x1, (float)y0, c); v[4] = tv((float)x1, (float)y1, c); v[5] = tv((float)x0, (float)y1, c);
}

static void rect_strip(TLV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = tv((float)x0, (float)y0, c); v[1] = tv((float)x1, (float)y0, c);
    v[2] = tv((float)x0, (float)y1, c); v[3] = tv((float)x1, (float)y1, c);
}

static void rect_fan(TLV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = tv((float)x0, (float)y0, c); v[1] = tv((float)x1, (float)y0, c);
    v[2] = tv((float)x1, (float)y1, c); v[3] = tv((float)x0, (float)y1, c);
}

/* the three rectangles every vertex-source scene draws */
#define R1 8, 8, 40, 30, 0x00FF0000
#define R2 50, 20, 100, 60, 0x0000FF00
#define R3 20, 70, 90, 120, 0x000000FF

static void want_three(void)
{
    want_fill(0x00202020);
    want_rect(R1);
    want_rect(R2);
    want_rect(R3);
}

/* user memory: list, strip and fan, one DrawPrimitiveUP each */
static void scene_up(void)
{
    TLV l[6], s[4], f[4];
    rect_list(l, R1);
    rect_strip(s, R2);
    rect_fan(f, R3);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, l, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, s, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLEFAN, 2, f, sizeof(TLV));
}

static IDirect3DVertexBuffer8 *make_vb(const void *data, UINT bytes, DWORD fvf, D3DPOOL pool)
{
    IDirect3DVertexBuffer8 *vb = NULL;
    BYTE *p;
    if (FAILED(IDirect3DDevice8_CreateVertexBuffer(g_dev, bytes, D3DUSAGE_WRITEONLY, fvf, pool, &vb))) return NULL;
    if (FAILED(IDirect3DVertexBuffer8_Lock(vb, 0, bytes, &p, 0))) {
        IDirect3DVertexBuffer8_Release(vb);
        return NULL;
    }
    CopyMemory(p, data, bytes);
    IDirect3DVertexBuffer8_Unlock(vb);
    return vb;
}

static IDirect3DIndexBuffer8 *make_ib(const void *data, UINT bytes, D3DFORMAT f)
{
    IDirect3DIndexBuffer8 *ib = NULL;
    BYTE *p;
    if (FAILED(IDirect3DDevice8_CreateIndexBuffer(g_dev, bytes, D3DUSAGE_WRITEONLY, f, D3DPOOL_DEFAULT, &ib))) return NULL;
    if (FAILED(IDirect3DIndexBuffer8_Lock(ib, 0, bytes, &p, 0))) {
        IDirect3DIndexBuffer8_Release(ib);
        return NULL;
    }
    CopyMemory(p, data, bytes);
    IDirect3DIndexBuffer8_Unlock(ib);
    return ib;
}

/* one vertex buffer with junk before each rectangle: DrawPrimitive's
 * StartVertex must skip it */
static BOOL scene_vb(void)
{
    TLV v[3 + 6 + 2 + 4 + 5 + 4];
    IDirect3DVertexBuffer8 *vb;
    int i;
    for (i = 0; i < (int)(sizeof v / sizeof v[0]); i++) v[i] = tv(0, 0, 0x00FFFFFF);     /* junk: would draw white */
    v[0] = tv(0, 0, 0x00FFFFFF); v[1] = tv(127, 0, 0x00FFFFFF); v[2] = tv(0, 127, 0x00FFFFFF);
    rect_list(v + 3, R1);
    rect_strip(v + 11, R2);
    rect_fan(v + 20, R3);
    vb = make_vb(v, sizeof v, TLV_FVF, D3DPOOL_DEFAULT);
    if (!vb) return FALSE;
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLELIST, 3, 2);
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 11, 2);
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLEFAN, 20, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DVertexBuffer8_Release(vb);
    return TRUE;
}

/* indexed: the three rectangles' 12 corners after 5 junk vertices; the
 * draws use BaseVertexIndex 5 and index ranges that start above 0 */
static BOOL scene_indexed(BOOL i32)
{
    TLV v[5 + 12];
    WORD i16[6 + 4 + 4 + 3];
    DWORD i32v[6 + 4 + 4 + 3];
    IDirect3DVertexBuffer8 *vb;
    IDirect3DIndexBuffer8 *ib;
    static const WORD idx[] = { 9, 9, 9,                    /* junk indices skipped by StartIndex */
                                0, 1, 2, 1, 3, 2,           /* R1 list (corners 0..3) */
                                4, 5, 6, 7,                 /* R2 strip (4..7) */
                                8, 9, 10, 11 };             /* R3 fan (8..11) */
    int i;
    TLV s[4];
    for (i = 0; i < 5; i++) v[i] = tv(0, 0, 0x00FFFFFF);
    rect_strip(s, R1);
    for (i = 0; i < 4; i++) v[5 + i] = s[i];
    rect_strip(v + 9, R2);
    rect_fan(v + 13, R3);
    for (i = 0; i < 17; i++) { i16[i] = idx[i]; i32v[i] = idx[i]; }
    vb = make_vb(v, sizeof v, TLV_FVF, D3DPOOL_DEFAULT);
    ib = i32 ? make_ib(i32v, sizeof i32v, D3DFMT_INDEX32) : make_ib(i16, sizeof i16, D3DFMT_INDEX16);
    if (!vb || !ib) {
        if (vb) IDirect3DVertexBuffer8_Release(vb);
        if (ib) IDirect3DIndexBuffer8_Release(ib);
        return FALSE;
    }
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TLV));
    IDirect3DDevice8_SetIndices(g_dev, ib, 5);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLELIST, 0, 4, 3, 2);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 4, 4, 9, 2);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLEFAN, 8, 4, 13, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetIndices(g_dev, NULL, 0);
    IDirect3DVertexBuffer8_Release(vb);
    IDirect3DIndexBuffer8_Release(ib);
    return TRUE;
}

/* DrawIndexedPrimitiveUP: indices into user-memory vertices, MinIndex 2 */
static void scene_indexed_up(void)
{
    TLV v[2 + 4];
    static const WORD idx[] = { 2, 3, 4, 3, 5, 4 };
    v[0] = tv(0, 0, 0x00FFFFFF); v[1] = tv(0, 0, 0x00FFFFFF);
    rect_strip(v + 2, R1);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawIndexedPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, 4, 2, idx, D3DFMT_INDEX16, v, sizeof(TLV));
    rect_strip(v + 2, R2);
    IDirect3DDevice8_DrawIndexedPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, 4, 2, idx, D3DFMT_INDEX16, v, sizeof(TLV));
    rect_strip(v + 2, R3);
    IDirect3DDevice8_DrawIndexedPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, 4, 2, idx, D3DFMT_INDEX16, v, sizeof(TLV));
}

/* points and lines: one-pixel points just off the pixel centres (D3D's
 * centres are at integers; a point at x.5 lies on the edge between two
 * pixels and either may be lit, as d3dtest's offsets avoid); a horizontal
 * line from x0 to x1 covers [x0, x1) of its row */
static void scene_points_lines(void)
{
    TLV p[4], l[4];
    p[0] = tv(10.1f, 10.17f, 0x00FF0000); p[1] = tv(20.1f, 10.17f, 0x0000FF00);
    p[2] = tv(30.1f, 12.17f, 0x000000FF); p[3] = tv(40.1f, 14.17f, 0x00FFFF00);
    TLV s[3];
    /* on the row's pixel centres (D3D: integer coordinates) */
    l[0] = tv(10.0f, 40.0f, 0x00FF00FF); l[1] = tv(60.0f, 40.0f, 0x00FF00FF);
    l[2] = tv(10.0f, 50.0f, 0x0000FFFF); l[3] = tv(90.0f, 50.0f, 0x0000FFFF);
    s[0] = tv(10.0f, 60.0f, 0x00FFFFFF); s[1] = tv(40.0f, 60.0f, 0x00FFFFFF); s[2] = tv(70.0f, 60.0f, 0x00FFFFFF);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_POINTLIST, 4, p, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_LINELIST, 2, l, sizeof(TLV));
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_LINESTRIP, 2, s, sizeof(TLV));
    want_fill(0x00202020);
    want[10][10] = 0x00FF0000; want[10][20] = 0x0000FF00; want[12][30] = 0x000000FF; want[14][40] = 0x00FFFF00;
    want_rect(10, 40, 60, 41, 0x00FF00FF);
    want_rect(10, 50, 90, 51, 0x0000FFFF);
    want_rect(10, 60, 70, 61, 0x00FFFFFF);
}

/* the depth test on the D16 buffer: far red, near blue over its right
 * half, then green between them over both: green shows over red only */
static void scene_depth(void)
{
    TLV v[6];
    int k;
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZFUNC, D3DCMP_LESS);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    rect_list(v, 10, 10, 110, 110, 0x00FF0000);
    for (k = 0; k < 6; k++) v[k].z = 0.8f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, 60, 10, 110, 110, 0x000000FF);
    for (k = 0; k < 6; k++) v[k].z = 0.2f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, 30, 40, 90, 80, 0x0000FF00);
    for (k = 0; k < 6; k++) v[k].z = 0.5f;
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ZENABLE, FALSE);
    want_fill(0x00202020);
    want_rect(10, 10, 60, 110, 0x00FF0000);
    want_rect(60, 10, 110, 110, 0x000000FF);
    want_rect(30, 40, 60, 80, 0x0000FF00);
}

/* 32-bit indices above 0xFFFF, with the loose range applications pass
 * (MinIndex 0, NumVertices the whole buffer): R1 from vertices 70000+ */
static BOOL scene_bigindex(void)
{
    enum { NV = 70004 };
    static const DWORD idx[6] = { 70000, 70001, 70002, 70001, 70003, 70002 };
    IDirect3DVertexBuffer8 *vb = NULL;
    IDirect3DIndexBuffer8 *ib;
    TLV *p, s[4];
    int i;
    if (FAILED(IDirect3DDevice8_CreateVertexBuffer(g_dev, NV * sizeof(TLV), D3DUSAGE_WRITEONLY, TLV_FVF, D3DPOOL_DEFAULT,
                                                   &vb)))
        return FALSE;
    if (FAILED(IDirect3DVertexBuffer8_Lock(vb, 0, 0, (BYTE **)&p, 0))) {
        IDirect3DVertexBuffer8_Release(vb);
        return FALSE;
    }
    for (i = 0; i < NV; i++) p[i] = tv(0, 0, 0x00FFFFFF);
    rect_strip(s, R1);
    for (i = 0; i < 4; i++) p[70000 + i] = s[i];
    IDirect3DVertexBuffer8_Unlock(vb);
    ib = make_ib(idx, sizeof idx, D3DFMT_INDEX32);
    if (!ib) {
        IDirect3DVertexBuffer8_Release(vb);
        return FALSE;
    }
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vb, sizeof(TLV));
    IDirect3DDevice8_SetIndices(g_dev, ib, 0);
    IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLELIST, 0, NV, 0, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetIndices(g_dev, NULL, 0);
    IDirect3DVertexBuffer8_Release(vb);
    IDirect3DIndexBuffer8_Release(ib);
    want_fill(0x00202020);
    want_rect(R1);
    return TRUE;
}

/* untransformed vertices: an orthographic projection that maps x, y in
 * [0, W] x [0, H] onto the target, y down, through world * view * proj */
static void ortho(D3DMATRIX *m)
{
    ZeroMemory(m, sizeof *m);
    m->_11 = 2.0f / W;
    m->_22 = -2.0f / H;
    m->_33 = 1.0f;
    m->_41 = -1.0f;
    m->_42 = 1.0f;
    m->_44 = 1.0f;
}

static void ident(D3DMATRIX *m)
{
    ZeroMemory(m, sizeof *m);
    m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
}

static LV lv(float x, float y, DWORD c)
{
    LV v;
    v.x = x; v.y = y; v.z = 0.5f; v.c = c;
    return v;
}

/* world = translate (6, 4), then scale 2: v' = (v + t) * 2. Set
 * directly, or as the scale with MultiplyTransform by the translation,
 * which gives translation * scale only in the right order (the other
 * order puts everything 6, 4 pixels off) */
static void scene_tnl(BOOL multiply)
{
    D3DMATRIX w, p, i, t, sc;
    LV v[6];
    int k;
    ident(&i);
    ident(&t);
    t._41 = 6.0f;
    t._42 = 4.0f;
    ident(&sc);
    sc._11 = sc._22 = 2.0f;
    w = sc;                             /* t * sc */
    w._41 = 12.0f;
    w._42 = 8.0f;
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    if (multiply) {
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &sc);
        IDirect3DDevice8_MultiplyTransform(g_dev, D3DTS_WORLD, &t);
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &i);
        IDirect3DDevice8_MultiplyTransform(g_dev, D3DTS_PROJECTION, &p);
    } else {
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &w);
        IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
    }
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    {
        static const int r[3][4] = { { 4, 4, 20, 15 }, { 25, 10, 50, 30 }, { 10, 35, 45, 58 } };
        static const DWORD col[3] = { 0x00FF0000, 0x0000FF00, 0x000000FF };
        for (k = 0; k < 3; k++) {
            float x0 = (float)r[k][0], y0 = (float)r[k][1], x1 = (float)r[k][2], y1 = (float)r[k][3];
            v[0] = lv(x0, y0, col[k]); v[1] = lv(x1, y0, col[k]); v[2] = lv(x0, y1, col[k]);
            v[3] = lv(x1, y0, col[k]); v[4] = lv(x1, y1, col[k]); v[5] = lv(x0, y1, col[k]);
            IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(LV));
        }
    }
    want_fill(0x00202020);
    want_rect((4 + 6) * 2, (4 + 4) * 2, (20 + 6) * 2, (15 + 4) * 2, 0x00FF0000);
    want_rect((25 + 6) * 2, (10 + 4) * 2, (50 + 6) * 2, (30 + 4) * 2, 0x0000FF00);
    want_rect((10 + 6) * 2, (35 + 4) * 2, (45 + 6) * 2, (58 + 4) * 2, 0x000000FF);
}

/* ------------------------------------------------------------ lighting */

static DWORD g_arg;                     /* a scene's parameter (run() takes none) */

/* a quad facing the viewer (normal toward -z), lit by one directional
 * light shining along +z with diffuse (0.5, 0.75, 1.0), material diffuse
 * white, ambient black: (128, 191, 255). The light has index 1000 (DX8
 * programs number lights freely; the HAL once kept only indices below
 * 32). g_arg 0: the light is switched off again: black. */
typedef struct { float x, y, z, nx, ny, nz; } NV;
#define NV_FVF (D3DFVF_XYZ | D3DFVF_NORMAL)
static void scene_light(void)
{
    D3DMATRIX i, p;
    D3DLIGHT8 l;
    D3DMATERIAL8 m;
    NV v[4];
    int k;
    ident(&i);
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
    ZeroMemory(&m, sizeof m);
    m.Diffuse.r = m.Diffuse.g = m.Diffuse.b = m.Diffuse.a = 1.0f;
    IDirect3DDevice8_SetMaterial(g_dev, &m);
    ZeroMemory(&l, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = 0.5f; l.Diffuse.g = 0.75f; l.Diffuse.b = 1.0f; l.Diffuse.a = 1.0f;
    l.Direction.z = 1.0f;
    IDirect3DDevice8_SetLight(g_dev, 1000, &l);
    IDirect3DDevice8_LightEnable(g_dev, 1000, TRUE);
    if (!g_arg) IDirect3DDevice8_LightEnable(g_dev, 1000, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_AMBIENT, 0);
    for (k = 0; k < 4; k++) { v[k].z = 0.5f; v[k].nx = v[k].ny = 0; v[k].nz = -1.0f; }
    v[0].x = 20; v[0].y = 20; v[1].x = 100; v[1].y = 20; v[2].x = 20; v[2].y = 100; v[3].x = 100; v[3].y = 100;
    IDirect3DDevice8_SetVertexShader(g_dev, NV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(NV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_LightEnable(g_dev, 1000, FALSE);
    want_fill(0x00202020);
    want_rect(20, 20, 100, 100, g_arg ? 0x0080BFFF : 0x00000000);
}

/* ------------------------------------------------------------ blending */

static DWORD sat(int v) { return v < 0 ? 0 : v > 255 ? 255 : (DWORD)v; }

static DWORD blend_expect(DWORD dst, DWORD src, DWORD op)
{
    DWORD out = 0;
    int s;
    for (s = 0; s < 24; s += 8) {
        int a = (int)((src >> s) & 0xFF), b = (int)((dst >> s) & 0xFF), r;
        switch (op) {
        case D3DBLENDOP_ADD: r = a + b; break;
        case D3DBLENDOP_SUBTRACT: r = a - b; break;
        case D3DBLENDOP_REVSUBTRACT: r = b - a; break;
        case D3DBLENDOP_MIN: r = a < b ? a : b; break;
        default: r = a > b ? a : b; break;
        }
        out |= sat(r) << s;
    }
    return out;
}

/* source ONE, destination ONE, one rectangle per operation over a
 * background of two colours (left and right half) */
static void scene_blendop(DWORD op)
{
    TLV v[6];
    DWORD bg1 = 0x00406080, bg2 = 0x00C0A020, src = 0x00805030;
    rect_list(v, 0, 0, W / 2, H, bg1);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    rect_list(v, W / 2, 0, W, H, bg2);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_SRCBLEND, D3DBLEND_ONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_DESTBLEND, D3DBLEND_ONE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_BLENDOP, op);
    rect_list(v, 16, 16, 112, 112, src);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_BLENDOP, D3DBLENDOP_ADD);
    want_rect(0, 0, W / 2, H, bg1);
    want_rect(W / 2, 0, W, H, bg2);
    want_rect(16, 16, W / 2, 112, blend_expect(bg1, src, op));
    want_rect(W / 2, 16, 112, 112, blend_expect(bg2, src, op));
}

/* the colour write mask: one channel (or two) of a white rectangle reach
 * the target */
static void scene_colorwrite(DWORD mask)
{
    TLV v[6];
    DWORD keep = 0x00406080, out = keep;
    if (mask & D3DCOLORWRITEENABLE_RED) out |= 0x00FF0000;
    if (mask & D3DCOLORWRITEENABLE_GREEN) out |= 0x0000FF00;
    if (mask & D3DCOLORWRITEENABLE_BLUE) out |= 0x000000FF;
    rect_list(v, 0, 0, W, H, keep);
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_COLORWRITEENABLE, mask);
    rect_list(v, 20, 30, 100, 90, 0x00FFFFFF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_COLORWRITEENABLE, 0xF);
    want_fill(keep);
    want_rect(20, 30, 100, 90, out);
}

/* ------------------------------------------------------------ textures */

static IDirect3DTexture8 *make_tex(UINT w, UINT h, UINT levels, DWORD (*texel)(UINT l, UINT x, UINT y))
{
    IDirect3DTexture8 *t = NULL;
    UINT l;
    if (FAILED(IDirect3DDevice8_CreateTexture(g_dev, w, h, levels, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t))) return NULL;
    for (l = 0; l < levels; l++) {
        D3DLOCKED_RECT lr;
        UINT x, y, lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        if (FAILED(IDirect3DTexture8_LockRect(t, l, &lr, NULL, 0))) {
            IDirect3DTexture8_Release(t);
            return NULL;
        }
        for (y = 0; y < lh; y++)
            for (x = 0; x < lw; x++) ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = texel(l, x, y);
        IDirect3DTexture8_UnlockRect(t, l);
    }
    return t;
}

static const DWORD checker[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00 };
static DWORD tx_checker(UINT l, UINT x, UINT y) { (void)l; return checker[(x + 2 * y) & 3]; }
static const DWORD level_col[3] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF };
static DWORD tx_levels(UINT l, UINT x, UINT y) { (void)x; (void)y; return level_col[l < 3 ? l : 2]; }

static TTLV ttv(float x, float y, float u, float v)
{
    TTLV t;
    t.x = x; t.y = y; t.z = 0.5f; t.rhw = 1.0f; t.c = 0xFFFFFFFF; t.u = u; t.v = v;
    return t;
}

static void tex_quad(float x0, float y0, float x1, float y1)
{
    TTLV v[4];
    v[0] = ttv(x0, y0, 0, 0); v[1] = ttv(x1, y0, 1, 0); v[2] = ttv(x0, y1, 0, 1); v[3] = ttv(x1, y1, 1, 1);
    IDirect3DDevice8_SetVertexShader(g_dev, TTLV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(TTLV));
}

static void tex_stage(IDirect3DTexture8 *t, DWORD mag, DWORD min, DWORD mip)
{
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)t);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, mag);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, min);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, mip);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
}

/* a 4x4 checker magnified 16 times with D3DTEXF_POINT: exact blocks */
static void scene_mag_point(IDirect3DTexture8 *t)
{
    int x, y;
    tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    tex_quad(0, 0, 64, 64);
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) want[y][x] = tx_checker(0, x / 16, y / 16) & 0x00FFFFFF;
}

/* the same with D3DTEXF_LINEAR: block centres keep the texel colour (the
 * runtime is told LINEAR = 2, which in DX7 numbering is LINEAR as well,
 * so this checks the filter reaches the sampler at all); between them the
 * colours mix, so a POINT result fails the second check */
static void mag_linear(IDirect3DTexture8 *t)
{
    D3DLOCKED_RECT lr;
    DWORD c, mixed;
    tex_stage(t, D3DTEXF_LINEAR, D3DTEXF_LINEAR, D3DTEXF_NONE);
    clear(0x00202020);
    if (!begin()) return;
    tex_quad(0, 0, 64, 64);
    end();
    if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) {
        check(FALSE, "magnify LINEAR: LockRect failed");
        return;
    }
    #define PX(x, y) widen(g_bpp == 16 ? ((const WORD *)((const BYTE *)lr.pBits + (y) * lr.Pitch))[x] \
                                       : ((const DWORD *)((const BYTE *)lr.pBits + (y) * lr.Pitch))[x])
    c = PX(24, 24);                     /* centre of texel (1, 1) */
    mixed = PX(16, 24);                 /* on the edge between texels (0, 1) and (1, 1) */
    IDirect3DSurface8_UnlockRect(g_rt);
    check(chan_diff(c, narrow(tx_checker(0, 1, 1))) <= 8, "magnify D3DTEXF_LINEAR: texel centre %06lx (want %06lx)", c,
          narrow(tx_checker(0, 1, 1) & 0x00FFFFFF));
    check(chan_diff(mixed, narrow(tx_checker(0, 0, 1))) > 32 && chan_diff(mixed, narrow(tx_checker(0, 1, 1))) > 32,
          "magnify D3DTEXF_LINEAR: between two texels %06lx is a mix", mixed);
}

/* a 64x64 texture with three coloured levels drawn at 32x32: level 1 */
static void scene_mip(IDirect3DTexture8 *t, DWORD mip)
{
    tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, mip);
    tex_quad(0, 0, 32, 32);
    want_fill(0x00202020);
    want_rect(0, 0, 32, 32, (mip == D3DTEXF_NONE ? level_col[0] : level_col[1]) & 0x00FFFFFF);
}

/* D3DTEXF_LINEAR between levels: drawn at 45 of 64 texels (LOD about
 * 0.5) the colour mixes level 0 (red) and level 1 (green); D3DTEXF_POINT
 * gives one of them (a mip filter read as DX7's POINT/NONE fails) */
static void mip_between(IDirect3DTexture8 *t)
{
    D3DLOCKED_RECT lr;
    DWORD c[2];
    int k;
    for (k = 0; k < 2; k++) {
        tex_stage(t, D3DTEXF_POINT, D3DTEXF_POINT, k ? D3DTEXF_LINEAR : D3DTEXF_POINT);
        clear(0x00202020);
        if (!begin()) return;
        tex_quad(0, 0, 45, 45);
        end();
        if (FAILED(IDirect3DSurface8_LockRect(g_rt, &lr, NULL, D3DLOCK_READONLY))) {
            check(FALSE, "mip between levels: LockRect failed");
            return;
        }
        c[k] = widen(g_bpp == 16 ? ((const WORD *)((const BYTE *)lr.pBits + 22 * lr.Pitch))[22]
                                 : ((const DWORD *)((const BYTE *)lr.pBits + 22 * lr.Pitch))[22]);
        IDirect3DSurface8_UnlockRect(g_rt);
    }
    check((((c[0] >> 16) & 0xFF) > 0xE0) != (((c[0] >> 8) & 0xFF) > 0xE0),
          "mip filter D3DTEXF_POINT at LOD 0.5: one level (%06lx)", c[0]);
    check(((c[1] >> 16) & 0xFF) > 0x30 && ((c[1] >> 16) & 0xFF) < 0xD0 && ((c[1] >> 8) & 0xFF) > 0x30 &&
          ((c[1] >> 8) & 0xFF) < 0xD0, "mip filter D3DTEXF_LINEAR at LOD 0.5: levels 0 and 1 mixed (%06lx)", c[1]);
}

/* ------------------------------------------------------------ cube maps */

static void run(void (*s)(void), const char *name, int tol);

/* A cube texture with mip levels in format f: face k, level l a solid
 * colour; drawn as 8 quads (face centres along +-X/Y/Z at level 0 and
 * level 1 by minification) with 3D texture coordinates, point sampled. */
static DWORD cube_col(DWORD f, DWORD l)
{
    static const DWORD c[6] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF };
    DWORD v = c[f];
    return l ? (v & 0xFF808080) | 0x00404040 : v;   /* level 1: the same hue, other values */
}

static WORD to565(DWORD c) { return (WORD)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F)); }
static WORD to1555(DWORD c) { return (WORD)(0x8000 | ((c >> 9) & 0x7C00) | ((c >> 6) & 0x03E0) | ((c >> 3) & 0x001F)); }
static WORD to4444(DWORD c) { return (WORD)(0xF000 | ((c >> 12) & 0x0F00) | ((c >> 8) & 0x00F0) | ((c >> 4) & 0x000F)); }

static IDirect3DCubeTexture8 *make_cube(D3DFORMAT fmt, UINT size)
{
    IDirect3DCubeTexture8 *t = NULL;
    DWORD f, l, x, y;
    if (FAILED(IDirect3DDevice8_CreateCubeTexture(g_dev, size, 2, 0, fmt, D3DPOOL_MANAGED, &t))) return NULL;
    for (f = 0; f < 6; f++)
        for (l = 0; l < 2; l++) {
            D3DLOCKED_RECT lr;
            DWORD n = size >> l, c = cube_col(f, l);
            if (FAILED(IDirect3DCubeTexture8_LockRect(t, (D3DCUBEMAP_FACES)f, l, &lr, NULL, 0))) {
                IDirect3DCubeTexture8_Release(t);
                return NULL;
            }
            if (fmt == D3DFMT_DXT1) {           /* 4x4 blocks: colour0 = colour1, all indices 0 */
                for (y = 0; y < (n + 3) / 4; y++)
                    for (x = 0; x < (n + 3) / 4; x++) {
                        WORD *b = (WORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 8);
                        b[0] = b[1] = to565(c);
                        b[2] = b[3] = 0;
                    }
            } else if (fmt == D3DFMT_DXT2 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT4 || fmt == D3DFMT_DXT5) {
                /* 16-byte blocks: an opaque alpha block (DXT2/3: all
                 * nibbles 15; DXT4/5: alpha0 = alpha1 = 255, indices 0),
                 * then the colour block as in DXT1 */
                for (y = 0; y < (n + 3) / 4; y++)
                    for (x = 0; x < (n + 3) / 4; x++) {
                        WORD *b = (WORD *)((BYTE *)lr.pBits + y * lr.Pitch + x * 16);
                        if (fmt == D3DFMT_DXT2 || fmt == D3DFMT_DXT3) b[0] = b[1] = b[2] = b[3] = 0xFFFF;
                        else { b[0] = 0xFFFF; b[1] = b[2] = b[3] = 0; }
                        b[4] = b[5] = to565(c);
                        b[6] = b[7] = 0;
                    }
            } else {
                for (y = 0; y < n; y++)
                    for (x = 0; x < n; x++) {
                        BYTE *p = (BYTE *)lr.pBits + y * lr.Pitch;
                        if (fmt == D3DFMT_R5G6B5) ((WORD *)p)[x] = to565(c);
                        else if (fmt == D3DFMT_A1R5G5B5) ((WORD *)p)[x] = to1555(c);
                        else if (fmt == D3DFMT_A4R4G4B4) ((WORD *)p)[x] = to4444(c);
                        else ((DWORD *)p)[x] = c;
                    }
            }
            IDirect3DCubeTexture8_UnlockRect(t, (D3DCUBEMAP_FACES)f, l);
        }
    return t;
}

typedef struct { float x, y, z, rhw; float u, v, w; } CUBEV;
#define CUBEV_FVF (D3DFVF_XYZRHW | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))

static void cube_quad(float x0, float y0, float x1, float y1, const float *dir)
{
    CUBEV v[4];
    int k;
    for (k = 0; k < 4; k++) {
        v[k].z = 0.5f; v[k].rhw = 1.0f;
        v[k].u = dir[0]; v[k].v = dir[1]; v[k].w = dir[2];
    }
    v[0].x = x0; v[0].y = y0; v[1].x = x1; v[1].y = y0; v[2].x = x0; v[2].y = y1; v[3].x = x1; v[3].y = y1;
    IDirect3DDevice8_SetVertexShader(g_dev, CUBEV_FVF);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(CUBEV));
}

/* level 0: the six faces in 20x20 quads (the direction constant over the
 * quad, so LOD 0); level 1 needs a derivative: a quad whose direction
 * changes by two texels per pixel would do, but a constant direction
 * gives LOD 0 everywhere, so level 1 is checked with MAXMIPLEVEL 1 */
static D3DFORMAT g_cubefmt;
static IDirect3DCubeTexture8 *g_cube;
static DWORD g_cubelvl;
static void s_cube(void)
{
    static const float dir[6][3] = { { 1, 0.1f, 0.1f }, { -1, 0.1f, 0.1f }, { 0.1f, 1, 0.1f },
                                     { 0.1f, -1, 0.1f }, { 0.1f, 0.1f, 1 }, { 0.1f, 0.1f, -1 } };
    DWORD f;
    IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)g_cube);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAXMIPLEVEL, g_cubelvl);
    want_fill(0x00202020);
    for (f = 0; f < 6; f++) {
        float x0 = (float)(4 + (f % 3) * 40), y0 = (float)(4 + (f / 3) * 40);
        cube_quad(x0, y0, x0 + 20, y0 + 20, dir[f]);
        want_rect((int)x0, (int)y0, (int)x0 + 20, (int)y0 + 20, cube_col(f, g_cubelvl) & 0x00FFFFFF);
    }
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAXMIPLEVEL, 0);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
}

static void cube_tests(void)
{
    static const struct { D3DFORMAT f; const char *n; int tol; } cf[] = {
        { D3DFMT_A8R8G8B8, "A8R8G8B8", 0 }, { D3DFMT_X8R8G8B8, "X8R8G8B8", 0 },
        { D3DFMT_R5G6B5, "R5G6B5", 8 }, { D3DFMT_A1R5G5B5, "A1R5G5B5", 8 }, { D3DFMT_A4R4G4B4, "A4R4G4B4", 17 },
        { D3DFMT_DXT1, "DXT1", 8 }, { D3DFMT_DXT2, "DXT2", 8 }, { D3DFMT_DXT3, "DXT3", 8 },
        { D3DFMT_DXT4, "DXT4", 8 }, { D3DFMT_DXT5, "DXT5", 8 },
    };
    char name[96];
    UINT i;
    for (i = 0; i < sizeof cf / sizeof cf[0]; i++) {
        g_cubefmt = cf[i].f;
        g_cube = make_cube(cf[i].f, 16);
        check(g_cube != NULL, "%s cube texture, 16x16, 2 levels (CreateCubeTexture)", cf[i].n);
        if (!g_cube) continue;
        for (g_cubelvl = 0; g_cubelvl < 2; g_cubelvl++) {
            wsprintfA(name, "%s cube map, six faces, level %lu", cf[i].n, g_cubelvl);
            run(s_cube, name, cf[i].tol);
        }
        IDirect3DCubeTexture8_Release(g_cube);
        g_cube = NULL;
    }
}

/* ------------------------------------------- vertex declarations (D7) */

/* Fixed-function "vertex shaders" made of a declaration only
 * (CreateVertexShader without a function: CREATEVERTEXSHADER, then
 * SETVERTEXSHADER with its handle). A declaration cannot describe
 * transformed vertices, so these scenes go through the ortho transform
 * (x, y in pixels) with lighting off unless said otherwise. */

static void xf_ortho(void)
{
    D3DMATRIX i, p;
    ident(&i);
    ortho(&p);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_WORLD, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_VIEW, &i);
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_PROJECTION, &p);
}

static DWORD make_decl(const DWORD *d, const char *what)
{
    DWORD h = 0;
    HRESULT hr = IDirect3DDevice8_CreateVertexShader(g_dev, d, NULL, &h, 0);
    check(SUCCEEDED(hr), "CreateVertexShader, declaration %s (%08lx), handle %lx", what, hr, h);
    return SUCCEEDED(hr) ? h : 0;
}

static void drop_decl(DWORD h)
{
    IDirect3DDevice8_SetVertexShader(g_dev, LV_FVF);
    if (h) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
}

static void lv_rect(LV *v, int x0, int y0, int x1, int y1, DWORD c)
{
    v[0] = lv((float)x0, (float)y0, c); v[1] = lv((float)x1, (float)y0, c); v[2] = lv((float)x0, (float)y1, c);
    v[3] = lv((float)x1, (float)y0, c); v[4] = lv((float)x1, (float)y1, c); v[5] = lv((float)x0, (float)y1, c);
}

/* one stream, position and D3DCOLOR: the LV_FVF layout as a declaration,
 * from user memory */
static void scene_decl_up(void)
{
    static const DWORD d[] = { D3DVSD_STREAM(0), D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
                               D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR), D3DVSD_END() };
    DWORD h = make_decl(d, "position + D3DCOLOR");
    LV v[18];
    want_three();
    if (!h) return;
    xf_ortho();
    lv_rect(v, R1);
    lv_rect(v + 6, R2);
    lv_rect(v + 12, R3);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 6, v, sizeof(LV));
    drop_decl(h);
}

/* positions (FLOAT3, 12 bytes) and colours (D3DCOLOR, then a DWORD the
 * declaration does not mention: stride 8) on two streams, 3 junk vertices before the 18 of the three
 * rectangles in both. g_arg bit 0: indexed (BaseVertexIndex 3, two junk
 * indices before StartIndex); bit 1: position on stream 3, colour on
 * stream 0 (the position need not be on stream 0) */
typedef struct { float x, y, z; } P3;
typedef struct { DWORD c, junk; } C4;
static BOOL scene_decl_streams(DWORD mode)
{
    DWORD ps = mode & 2 ? 3 : 0, cs = mode & 2 ? 0 : 1, h, i;
    DWORD d[8];
    P3 pos[3 + 18];
    C4 col[3 + 18];
    LV v[18];
    WORD idx[2 + 18];
    IDirect3DVertexBuffer8 *vp, *vc;
    IDirect3DIndexBuffer8 *ib = NULL;
    want_three();
    d[0] = D3DVSD_STREAM(ps);
    d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
    d[2] = D3DVSD_STREAM(cs);
    d[3] = D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR);
    d[4] = D3DVSD_END();
    lv_rect(v, R1);
    lv_rect(v + 6, R2);
    lv_rect(v + 12, R3);
    pos[0].x = 0; pos[0].y = 0; pos[1].x = 127; pos[1].y = 0; pos[2].x = 0; pos[2].y = 127;    /* junk: covers all */
    for (i = 0; i < 3; i++) { pos[i].z = 0.5f; col[i].c = 0xFFFFFFFF; col[i].junk = 0; }
    for (i = 0; i < 18; i++) {
        pos[3 + i].x = v[i].x; pos[3 + i].y = v[i].y; pos[3 + i].z = 0.5f;
        col[3 + i].junk = 0xFFFFFFFF;   /* white if read as the next vertex's colour */
        col[3 + i].c = v[i].c;
    }
    idx[0] = idx[1] = 20;               /* junk, before StartIndex */
    for (i = 0; i < 18; i++) idx[2 + i] = (WORD)i;
    vp = make_vb(pos, sizeof pos, 0, D3DPOOL_DEFAULT);
    vc = make_vb(col, sizeof col, 0, D3DPOOL_DEFAULT);
    if (mode & 1) ib = make_ib(idx, sizeof idx, D3DFMT_INDEX16);
    h = make_decl(d, mode & 2 ? "position on stream 3, D3DCOLOR on 0" : "position on 0, D3DCOLOR on 1");
    if (!vp || !vc || ((mode & 1) && !ib) || !h) {
        if (vp) IDirect3DVertexBuffer8_Release(vp);
        if (vc) IDirect3DVertexBuffer8_Release(vc);
        if (ib) IDirect3DIndexBuffer8_Release(ib);
        drop_decl(h);
        return FALSE;
    }
    xf_ortho();
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_SetStreamSource(g_dev, ps, vp, sizeof(P3));
    IDirect3DDevice8_SetStreamSource(g_dev, cs, vc, sizeof(C4));
    if (mode & 1) {
        IDirect3DDevice8_SetIndices(g_dev, ib, 3);
        IDirect3DDevice8_DrawIndexedPrimitive(g_dev, D3DPT_TRIANGLELIST, 0, 18, 2, 6);
        IDirect3DDevice8_SetIndices(g_dev, NULL, 0);
        IDirect3DIndexBuffer8_Release(ib);
    } else
        IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLELIST, 3, 6);
    IDirect3DDevice8_SetStreamSource(g_dev, ps, NULL, 0);
    IDirect3DDevice8_SetStreamSource(g_dev, cs, NULL, 0);
    IDirect3DVertexBuffer8_Release(vp);
    IDirect3DVertexBuffer8_Release(vc);
    drop_decl(h);
    return TRUE;
}

/* FLOAT2 texture coordinates on stream 1 as TEXCOORD0 (g_arg 0; 8 more
 * bytes the declaration does not mention after each), or as
 * TEXCOORD1 behind a TEXCOORD0 of junk (1; stage 0 reads set 1), the
 * position on stream 0: the 4x4 checker magnified 16 times (as
 * scene_mag_point). For fixed-function vertex processing the DX8 runtime
 * takes only the FVF's types and no SKIP (decl_probe), so SHORT2, UBYTE4
 * and SKIP wait for vertex shaders. */
static IDirect3DTexture8 *g_dtex;
static BOOL scene_decl_tc(DWORD set1)
{
    static const float q[4][2] = { { 0, 0 }, { 64, 0 }, { 0, 64 }, { 64, 64 } };
    P3 pos[4];
    float tc[4][4];                     /* set 0 (junk with set1), set 1 */
    DWORD d[7], h, i;
    int x, y;
    IDirect3DVertexBuffer8 *vp, *vt;
    want_fill(0x00202020);
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) want[y][x] = tx_checker(0, x / 16, y / 16) & 0x00FFFFFF;
    for (i = 0; i < 4; i++) {
        float u = q[i][0] > 0 ? 1.0f : 0.0f, v = q[i][1] > 0 ? 1.0f : 0.0f;
        pos[i].x = q[i][0]; pos[i].y = q[i][1]; pos[i].z = 0.5f;
        if (set1) { tc[i][0] = 0.6f; tc[i][1] = 0.6f; tc[i][2] = u; tc[i][3] = v; }
        else { tc[i][0] = u; tc[i][1] = v; tc[i][2] = tc[i][3] = 0.6f; }
    }
    d[0] = D3DVSD_STREAM(0);
    d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
    d[2] = D3DVSD_STREAM(1);
    d[3] = D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2);
    d[4] = set1 ? D3DVSD_REG(D3DVSDE_TEXCOORD1, D3DVSDT_FLOAT2) : D3DVSD_END();
    d[5] = D3DVSD_END();                /* set 0 alone: the stream's stride (16) is past its 8 bytes */
    vp = make_vb(pos, sizeof pos, 0, D3DPOOL_DEFAULT);
    vt = make_vb(tc, sizeof tc, 0, D3DPOOL_DEFAULT);
    h = make_decl(d, set1 ? "TEXCOORD0 + TEXCOORD1 on stream 1" : "TEXCOORD0 on stream 1, stride 16");
    if (!vp || !vt || !h || !g_dtex) {
        if (vp) IDirect3DVertexBuffer8_Release(vp);
        if (vt) IDirect3DVertexBuffer8_Release(vt);
        drop_decl(h);
        return FALSE;
    }
    xf_ortho();
    tex_stage(g_dtex, D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_TEXCOORDINDEX, set1);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vp, sizeof(P3));
    IDirect3DDevice8_SetStreamSource(g_dev, 1, vt, sizeof tc[0]);
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 0, 2);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetStreamSource(g_dev, 1, NULL, 0);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_TEXCOORDINDEX, 0);
    IDirect3DVertexBuffer8_Release(vp);
    IDirect3DVertexBuffer8_Release(vt);
    drop_decl(h);
    return TRUE;
}

/* which declarations the runtime takes for fixed-function vertex
 * processing: logged, not checked (the runtime's rule, not ours) */
static void decl_probe(void)
{
    static const struct { DWORD reg, type; const char *n; } pr[] = {
        { D3DVSDE_DIFFUSE, D3DVSDT_FLOAT4, "FLOAT4 diffuse" }, { D3DVSDE_DIFFUSE, D3DVSDT_UBYTE4, "UBYTE4 diffuse" },
        { D3DVSDE_TEXCOORD0, D3DVSDT_SHORT2, "SHORT2 texcoord" }, { D3DVSDE_TEXCOORD0, D3DVSDT_UBYTE4, "UBYTE4 texcoord" },
        { D3DVSDE_TEXCOORD0, D3DVSDT_D3DCOLOR, "D3DCOLOR texcoord" }, { D3DVSDE_NORMAL, D3DVSDT_SHORT4, "SHORT4 normal" },
        { D3DVSDE_PSIZE, D3DVSDT_FLOAT1, "FLOAT1 point size" }, { D3DVSDE_SPECULAR, D3DVSDT_D3DCOLOR, "D3DCOLOR specular" },
    };
    DWORD d[5], h, i;
    {
        HRESULT hr;
        d[0] = D3DVSD_STREAM(0);
        d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
        d[2] = D3DVSD_SKIP(1);
        d[3] = D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR);
        d[4] = D3DVSD_END();
        h = 0;
        hr = IDirect3DDevice8_CreateVertexShader(g_dev, d, NULL, &h, 0);
        say("declaration probe: position, SKIP(1), D3DCOLOR: %s (%08lx)", SUCCEEDED(hr) ? "taken" : "refused", hr);
        if (SUCCEEDED(hr)) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
    }
    for (i = 0; i < sizeof pr / sizeof pr[0]; i++) {
        HRESULT hr;
        d[0] = D3DVSD_STREAM(0);
        d[1] = D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
        d[2] = D3DVSD_REG(pr[i].reg, pr[i].type);
        d[3] = D3DVSD_END();
        h = 0;
        hr = IDirect3DDevice8_CreateVertexShader(g_dev, d, NULL, &h, 0);
        say("declaration probe: position + %s: %s (%08lx)", pr[i].n, SUCCEEDED(hr) ? "taken" : "refused", hr);
        if (SUCCEEDED(hr)) IDirect3DDevice8_DeleteVertexShader(g_dev, h);
    }
}

/* scene_light's quad with the normals on stream 1: (128, 191, 255) */
static BOOL scene_decl_light(void)
{
    static const DWORD d[] = { D3DVSD_STREAM(0), D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3), D3DVSD_STREAM(1),
                               D3DVSD_REG(D3DVSDE_NORMAL, D3DVSDT_FLOAT3), D3DVSD_END() };
    static const P3 pos[4] = { { 20, 20, 0.5f }, { 100, 20, 0.5f }, { 20, 100, 0.5f }, { 100, 100, 0.5f } };
    static const P3 nrm[4] = { { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 } };
    D3DLIGHT8 l;
    D3DMATERIAL8 m;
    DWORD h;
    IDirect3DVertexBuffer8 *vp = make_vb(pos, sizeof pos, 0, D3DPOOL_DEFAULT), *vn = make_vb(nrm, sizeof nrm, 0, D3DPOOL_DEFAULT);
    want_fill(0x00202020);
    want_rect(20, 20, 100, 100, 0x0080BFFF);
    h = make_decl(d, "normals on stream 1");
    if (!vp || !vn || !h) {
        if (vp) IDirect3DVertexBuffer8_Release(vp);
        if (vn) IDirect3DVertexBuffer8_Release(vn);
        drop_decl(h);
        return FALSE;
    }
    xf_ortho();
    ZeroMemory(&m, sizeof m);
    m.Diffuse.r = m.Diffuse.g = m.Diffuse.b = m.Diffuse.a = 1.0f;
    IDirect3DDevice8_SetMaterial(g_dev, &m);
    ZeroMemory(&l, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = 0.5f; l.Diffuse.g = 0.75f; l.Diffuse.b = 1.0f; l.Diffuse.a = 1.0f;
    l.Direction.z = 1.0f;
    IDirect3DDevice8_SetLight(g_dev, 7, &l);
    IDirect3DDevice8_LightEnable(g_dev, 7, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, TRUE);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_AMBIENT, 0);
    IDirect3DDevice8_SetVertexShader(g_dev, h);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, vp, sizeof(P3));
    IDirect3DDevice8_SetStreamSource(g_dev, 1, vn, sizeof(P3));
    IDirect3DDevice8_DrawPrimitive(g_dev, D3DPT_TRIANGLESTRIP, 0, 2);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_LightEnable(g_dev, 7, FALSE);
    IDirect3DDevice8_SetStreamSource(g_dev, 0, NULL, 0);
    IDirect3DDevice8_SetStreamSource(g_dev, 1, NULL, 0);
    IDirect3DVertexBuffer8_Release(vp);
    IDirect3DVertexBuffer8_Release(vn);
    drop_decl(h);
    return TRUE;
}

/* -------------------------------- projected texgen behind a bump stage */

/* BumpWaves' water (DX8.1 SDK; drew as stripes, 2026-11-07): stage 1
 * looks its texture up through D3DTSS_TCI_CAMERASPACEPOSITION, the
 * texture matrix and D3DTTFF_COUNT3 | PROJECTED, behind a BUMPENVMAP
 * stage 0. Here: a quad over x, y in [0, 64) pixels (ortho, view and world
 * identity, so camera space is pixels) with z from 0.25 at x = 0 to 0.75
 * at x = 64; the matrix gives (A x, A y, z), so u = A x / z; the texture
 * has four columns (red, green, blue, yellow), point sampled, clamped.
 * g_arg 0: stage 0 passes white, no bump; 1: stage 0 BUMPENVMAP with
 * (du, dv) = 0; 2: du = 64 (V8U8), BUMPENVMAT00 0.25: u += 0.126, added
 * after the divide. */
#define PB_A (0.75f / 64.0f)
static DWORD tx_cols(UINT l, UINT x, UINT y) { (void)l; (void)y; return checker[x & 3]; }
static IDirect3DTexture8 *g_ptex;

static IDirect3DTexture8 *make_bump(BYTE du)
{
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT lr;
    UINT x, y;
    if (FAILED(IDirect3DDevice8_CreateTexture(g_dev, 4, 4, 1, 0, D3DFMT_V8U8, D3DPOOL_MANAGED, &t))) return NULL;
    if (FAILED(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0))) { IDirect3DTexture8_Release(t); return NULL; }
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) ((WORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = du;   /* dv 0 */
    IDirect3DTexture8_UnlockRect(t, 0);
    return t;
}

typedef struct { float x, y, z, u, v; } PBV;
static BOOL scene_projbump(DWORD mode)
{
    PBV q[4];
    D3DMATRIX tm;
    IDirect3DTexture8 *bump = NULL;
    float off = 0.0f;
    int x, y;
    static const float qx[4] = { 0, 64, 0, 64 }, qy[4] = { 0, 0, 64, 64 };
    for (x = 0; x < 4; x++) {
        q[x].x = qx[x]; q[x].y = qy[x]; q[x].z = 0.25f + 0.5f * qx[x] / 64.0f; q[x].u = q[x].v = 0.5f;
    }
    want_fill(0x00202020);
    if (mode == 2) off = (64.0f / 127.0f) * 0.25f;
    for (y = 0; y < 64; y++)
        for (x = 0; x < 64; x++) {
            float xc = x + 0.5f, z = 0.25f + 0.5f * xc / 64.0f, u = PB_A * xc / z + off, t = u * 4.0f;
            int k = t < 0 ? 0 : t >= 3.999f ? 3 : (int)t;
            want[y][x] = checker[k] & 0x00FFFFFF;
            if (t - (float)(int)t < 0.03f || t - (float)(int)t > 0.97f) anyok[y][x] = 1;
        }
    if (!g_ptex) return FALSE;
    if (mode) {
        bump = make_bump(mode == 2 ? 64 : 0);
        if (!bump) return FALSE;
    }
    xf_ortho();
    ZeroMemory(&tm, sizeof tm);
    tm._11 = PB_A; tm._22 = PB_A; tm._33 = 1.0f;
    IDirect3DDevice8_SetTransform(g_dev, D3DTS_TEXTURE1, &tm);
    if (mode) {
        IDirect3DDevice8_SetTexture(g_dev, 0, (IDirect3DBaseTexture8 *)bump);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAP);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG2, D3DTA_CURRENT);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT00, 0x3E800000);     /* 0.25 */
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT01, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT10, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_BUMPENVMAT11, 0);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    } else {
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    }
    IDirect3DDevice8_SetTexture(g_dev, 1, (IDirect3DBaseTexture8 *)g_ptex);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_MINFILTER, D3DTEXF_POINT);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION | 1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
    IDirect3DDevice8_SetTextureStageState(g_dev, 2, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetVertexShader(g_dev, D3DFVF_XYZ | D3DFVF_TEX1);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(PBV));
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXCOORDINDEX, 1);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTextureStageState(g_dev, 1, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    IDirect3DDevice8_SetTexture(g_dev, 1, NULL);
    IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
    if (bump) IDirect3DTexture8_Release(bump);
    return TRUE;
}

/* ------------------------------------------------- state blocks (D7) */

/* Four rectangles coloured by the texture factor (stage 0 selects
 * TFACTOR), each drawn after a state-block step: (1) a block recorded
 * with TFACTOR red: recording must not change the device, blue; (2) the
 * block applied: red; (3) green captured into it, blue set, applied:
 * green; (4) CreateStateBlock(D3DSBT_ALL) over yellow, blue set, applied:
 * yellow. The runtime hands these to the driver (DP2 STATESET); ignored,
 * CD3DFont's states leaked into the samples' scenes (2026-11-07). */
static void tf_rect(int x0, int y0, int x1, int y1)
{
    TLV v[6];
    rect_list(v, x0, y0, x1, y1, 0);
    IDirect3DDevice8_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, 2, v, sizeof(TLV));
}

static void scene_stateblock(void)
{
    DWORD h = 0, h2 = 0;
    HRESULT hr;
    IDirect3DDevice8_SetVertexShader(g_dev, TLV_FVF);
    IDirect3DDevice8_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    IDirect3DDevice8_BeginStateBlock(g_dev);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFFFF0000);
    hr = IDirect3DDevice8_EndStateBlock(g_dev, &h);
    check(SUCCEEDED(hr), "BeginStateBlock/EndStateBlock (%08lx), handle %lx", hr, h);
    tf_rect(8, 8, 56, 56);                                  /* blue */
    IDirect3DDevice8_ApplyStateBlock(g_dev, h);
    tf_rect(72, 8, 120, 56);                                /* red */
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF00FF00);
    IDirect3DDevice8_CaptureStateBlock(g_dev, h);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    IDirect3DDevice8_ApplyStateBlock(g_dev, h);
    tf_rect(8, 72, 56, 120);                                /* green */
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFFFFFF00);
    hr = IDirect3DDevice8_CreateStateBlock(g_dev, D3DSBT_ALL, &h2);
    check(SUCCEEDED(hr), "CreateStateBlock(D3DSBT_ALL) (%08lx), handle %lx", hr, h2);
    IDirect3DDevice8_SetRenderState(g_dev, D3DRS_TEXTUREFACTOR, 0xFF0000FF);
    if (h2) IDirect3DDevice8_ApplyStateBlock(g_dev, h2);
    tf_rect(72, 72, 120, 120);                              /* yellow */
    if (h) IDirect3DDevice8_DeleteStateBlock(g_dev, h);
    if (h2) IDirect3DDevice8_DeleteStateBlock(g_dev, h2);
    want_fill(0x00202020);
    want_rect(8, 8, 56, 56, 0x000000FF);
    want_rect(72, 8, 120, 56, 0x00FF0000);
    want_rect(8, 72, 56, 120, 0x0000FF00);
    want_rect(72, 72, 120, 120, 0x00FFFF00);
}

/* ------------------------------------------------------------ runner */

typedef void (*SCENE)(void);

static void run(SCENE s, const char *name, int tol)
{
    base_state();
    clear(0x00202020);
    if (!begin()) {
        check(FALSE, "%s: BeginScene failed", name);
        return;
    }
    s();
    end();
    compare(name, tol);
}

static void s_blendop(void) { scene_blendop(g_arg); }
static void s_colorwrite(void) { scene_colorwrite(g_arg); }
static void s_tnl(void) { scene_tnl(g_arg != 0); }
static void s_three_up(void) { scene_up(); want_three(); }
static void s_three_iup(void) { scene_indexed_up(); want_three(); }
static BOOL g_ok;
static void s_three_vb(void) { g_ok = scene_vb(); want_three(); }
static void s_three_ib(void) { g_ok = scene_indexed(g_arg != 0); want_three(); }
static IDirect3DTexture8 *g_tex;
static void s_mag_point(void) { scene_mag_point(g_tex); }
static void s_mip(void) { scene_mip(g_tex, g_arg); }
static void s_bigindex(void) { g_ok = scene_bigindex(); }
static void s_decl_streams(void) { g_ok = scene_decl_streams(g_arg); }
static void s_decl_tc(void) { g_ok = scene_decl_tc(g_arg); }
static void s_decl_light(void) { g_ok = scene_decl_light(); }
static void s_projbump(void) { g_ok = scene_projbump(g_arg); }

static void caps_and_formats(D3DDISPLAYMODE *dm)
{
    D3DCAPS8 c;
    static const struct { D3DFORMAT f; DWORD usage; D3DRESOURCETYPE rt; const char *name; BOOL want; } fm[] = {
        { D3DFMT_A8R8G8B8, 0, D3DRTYPE_TEXTURE, "A8R8G8B8 texture", TRUE },
        { D3DFMT_X8R8G8B8, 0, D3DRTYPE_TEXTURE, "X8R8G8B8 texture", TRUE },
        { D3DFMT_R5G6B5, 0, D3DRTYPE_TEXTURE, "R5G6B5 texture", TRUE },
        { D3DFMT_A1R5G5B5, 0, D3DRTYPE_TEXTURE, "A1R5G5B5 texture", TRUE },
        { D3DFMT_A4R4G4B4, 0, D3DRTYPE_TEXTURE, "A4R4G4B4 texture", TRUE },
        { D3DFMT_DXT1, 0, D3DRTYPE_TEXTURE, "DXT1 texture", TRUE },
        { D3DFMT_DXT5, 0, D3DRTYPE_TEXTURE, "DXT5 texture", TRUE },
        { D3DFMT_V8U8, 0, D3DRTYPE_TEXTURE, "V8U8 texture", TRUE },
        { D3DFMT_A8R8G8B8, 0, D3DRTYPE_CUBETEXTURE, "A8R8G8B8 cube texture", TRUE },
        { D3DFMT_D16, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, "D16 depth", TRUE },
        { D3DFMT_D24S8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, "D24S8 depth", TRUE },
        { D3DFMT_D24X8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, "D24X8 depth", TRUE },
        { D3DFMT_L8, 0, D3DRTYPE_TEXTURE, "L8 texture (not offered)", FALSE },
        { D3DFMT_A8R8G8B8, 0, D3DRTYPE_VOLUMETEXTURE, "volume texture (not offered)", FALSE },
    };
    UINT i;
    HRESULT hr = IDirect3D8_GetDeviceCaps(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &c);
    check(SUCCEEDED(hr), "GetDeviceCaps(HAL) (%08lx)", hr);
    if (FAILED(hr)) return;
    say("caps: DevCaps %08lx, PrimitiveMiscCaps %08lx, RasterCaps %08lx, TextureCaps %08lx, TextureFilterCaps %08lx",
        c.DevCaps, c.PrimitiveMiscCaps, c.RasterCaps, c.TextureCaps, c.TextureFilterCaps);
    say("caps: MaxStreams %lu, MaxVertexIndex %lx, VS %lx, PS %lx, lights %lu, clip planes %lu, stages %lu",
        c.MaxStreams, c.MaxVertexIndex, c.VertexShaderVersion, c.PixelShaderVersion, c.MaxActiveLights,
        c.MaxUserClipPlanes, c.MaxTextureBlendStages);
    check(c.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT, "the HAL does transform and lighting");
    check(c.MaxStreams == 16, "MaxStreams %lu: 16 (declarations over streams, D7)", c.MaxStreams);
    check(c.VertexShaderVersion == 0 && c.PixelShaderVersion == 0, "no shader versions (phase 6)");
    check((c.PrimitiveMiscCaps & (D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_COLORWRITEENABLE)) ==
          (D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_COLORWRITEENABLE), "BLENDOP and COLORWRITEENABLE caps");
    for (i = 0; i < sizeof fm / sizeof fm[0]; i++) {
        hr = IDirect3D8_CheckDeviceFormat(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dm->Format, fm[i].usage, fm[i].rt,
                                          fm[i].f);
        check(SUCCEEDED(hr) == fm[i].want, "CheckDeviceFormat %s: %s (%08lx)", fm[i].name,
              SUCCEEDED(hr) ? "yes" : "no", hr);
    }
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

typedef IDirect3D8 *(WINAPI *CREATE8)(UINT);

static void tests(void)
{
    WNDCLASSA wc;
    HWND hwnd;
    HMODULE lib = LoadLibraryA("d3d8.dll");
    CREATE8 create = lib ? (CREATE8)(void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    D3DDISPLAYMODE dm;
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr;
    static const DWORD ops[5] = { D3DBLENDOP_ADD, D3DBLENDOP_SUBTRACT, D3DBLENDOP_REVSUBTRACT, D3DBLENDOP_MIN,
                                  D3DBLENDOP_MAX };
    static const char *opn[5] = { "ADD", "SUBTRACT", "REVSUBTRACT", "MIN", "MAX" };
    static const DWORD masks[3] = { D3DCOLORWRITEENABLE_RED, D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE, 0 };
    char name[64];
    int i;

    if (!create || !(g_d3d = create(D3D_SDK_VERSION))) {
        check(FALSE, "Direct3DCreate8 (d3d8.dll %s)", lib ? "loaded" : "missing");
        return;
    }
    hr = IDirect3D8_GetAdapterDisplayMode(g_d3d, D3DADAPTER_DEFAULT, &dm);
    check(SUCCEEDED(hr), "desktop %lux%lu, format %lu", dm.Width, dm.Height, (DWORD)dm.Format);
    if (FAILED(hr)) return;
    caps_and_formats(&dm);

    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8test";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(0, "d3d8test", "d3d8test", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, wc.hInstance,
                           NULL);
    ZeroMemory(&pp, sizeof pp);
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = dm.Format;
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.hDeviceWindow = hwnd;
    hr = IDirect3D8_CreateDevice(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                 &pp, &g_dev);
    check(SUCCEEDED(hr), "CreateDevice HAL, hardware vertex processing (%08lx)", hr);
    if (FAILED(hr)) return;
    g_fmt = dm.Format;
    g_bpp = (dm.Format == D3DFMT_R5G6B5) ? 16 : 32;
    hr = IDirect3DDevice8_CreateRenderTarget(g_dev, W, H, g_fmt, D3DMULTISAMPLE_NONE, TRUE, &g_rt);
    check(SUCCEEDED(hr), "lockable render target (%08lx)", hr);
    if (SUCCEEDED(hr)) {
        hr = IDirect3DDevice8_CreateDepthStencilSurface(g_dev, W, H, D3DFMT_D16, D3DMULTISAMPLE_NONE, &g_z);
        check(SUCCEEDED(hr), "D16 depth buffer (%08lx)", hr);
    }
    if (SUCCEEDED(hr)) {
        hr = IDirect3DDevice8_SetRenderTarget(g_dev, g_rt, g_z);
        check(SUCCEEDED(hr), "SetRenderTarget (%08lx)", hr);
    }
    if (FAILED(hr)) goto out;

    base_state();
    clear(0x00336699);
    compare("Clear", 0);
    run(s_three_up, "DrawPrimitiveUP: list, strip, fan (SETSTREAMSOURCEUM)", 0);
    run(s_three_vb, "DrawPrimitive from a vertex buffer at StartVertex 3, 11, 20", 0);
    check(g_ok, "vertex buffer created");
    g_arg = 0;
    run(s_three_ib, "DrawIndexedPrimitive, 16-bit indices, BaseVertexIndex 5, MinIndex 0/4/8", 0);
    check(g_ok, "16-bit index buffer created");
    g_arg = 1;
    run(s_three_ib, "DrawIndexedPrimitive, 32-bit indices", 0);
    check(g_ok, "32-bit index buffer created");
    run(s_three_iup, "DrawIndexedPrimitiveUP, MinIndex 2", 0);
    run(scene_points_lines, "points, lines, a line strip", 0);
    run(scene_depth, "depth test LESS on D16", 0);
    g_arg = 1;
    run(scene_light, "a directional light with index 1000", 2);
    g_arg = 0;
    run(scene_light, "light 1000 switched off: black", 0);
    run(s_bigindex, "32-bit indices 70000-70003, MinIndex 0, NumVertices 70004", 0);
    check(g_ok, "70004-vertex buffer and its index buffer created");
    g_arg = 0;
    run(s_tnl, "untransformed vertices: SetTransform world (translate * scale), view, projection", 1);
    g_arg = 1;
    run(s_tnl, "untransformed vertices: MultiplyTransform (scale, then by the translation)", 1);
    for (i = 0; i < 5; i++) {
        g_arg = ops[i];
        wsprintfA(name, "blend operation %s", opn[i]);
        run(s_blendop, name, 1);
    }
    for (i = 0; i < 3; i++) {
        g_arg = masks[i];
        wsprintfA(name, "COLORWRITEENABLE %lx", masks[i]);
        run(s_colorwrite, name, 0);
    }
    g_tex = make_tex(4, 4, 1, tx_checker);
    check(g_tex != NULL, "4x4 managed texture");
    if (g_tex) {
        run(s_mag_point, "magnify D3DTEXF_POINT", 0);
        base_state();
        mag_linear(g_tex);
        IDirect3DTexture8_Release(g_tex);
    }
    cube_tests();
    run(scene_stateblock, "state blocks: record, apply, capture, CreateStateBlock(ALL)", 0);
    g_ptex = make_tex(4, 4, 1, tx_cols);
    for (i = 0; i < 3; i++) {
        static const char *pn[3] = { "camera-space texgen, COUNT3 | PROJECTED", "the same behind BUMPENVMAP, bump 0",
                                     "the same behind BUMPENVMAP, du 64 x 0.25" };
        g_arg = (DWORD)i;
        run(s_projbump, pn[i], 0);
        check(g_ok, "%s: set up", pn[i]);
    }
    if (g_ptex) IDirect3DTexture8_Release(g_ptex);
    decl_probe();
    run(scene_decl_up, "declaration: position + D3DCOLOR, DrawPrimitiveUP", 1);
    for (i = 0; i < 4; i++) {
        static const char *dn[4] = { "streams 0 + 1, DrawPrimitive at 3", "streams 0 + 1, indexed, base 3",
                                     "streams 3 + 0, DrawPrimitive at 3", "streams 3 + 0, indexed, base 3" };
        g_arg = (DWORD)i;
        wsprintfA(name, "declaration: %s", dn[i]);
        run(s_decl_streams, name, 1);
        check(g_ok, "%s: buffers and declaration created", name);
    }
    g_dtex = make_tex(4, 4, 1, tx_checker);
    for (i = 0; i < 2; i++) {
        g_arg = (DWORD)i;
        run(s_decl_tc, i ? "declaration: TEXCOORD1 on stream 1, stage 0 reads set 1" : "declaration: TEXCOORD0 on stream 1, stride 16", 0);
        check(g_ok, "texture-coordinate scene %d set up", i);
    }
    if (g_dtex) IDirect3DTexture8_Release(g_dtex);
    run(s_decl_light, "declaration: normals on stream 1, lit", 2);
    check(g_ok, "lit declaration scene set up");
    g_tex = make_tex(64, 64, 3, tx_levels);
    check(g_tex != NULL, "64x64 texture, 3 levels");
    if (g_tex) {
        g_arg = D3DTEXF_NONE;
        run(s_mip, "minify, mip filter D3DTEXF_NONE: level 0", 0);
        g_arg = D3DTEXF_POINT;
        run(s_mip, "minify, mip filter D3DTEXF_POINT: level 1", 0);
        g_arg = D3DTEXF_LINEAR;
        run(s_mip, "minify, mip filter D3DTEXF_LINEAR at LOD 1: level 1", 2);
        base_state();
        mip_between(g_tex);
        IDirect3DDevice8_SetTexture(g_dev, 0, NULL);
        IDirect3DTexture8_Release(g_tex);
    }
out:
    if (g_z) IDirect3DSurface8_Release(g_z);
    if (g_rt) IDirect3DSurface8_Release(g_rt);
    IDirect3DDevice8_Release(g_dev);
    IDirect3D8_Release(g_d3d);
    DestroyWindow(hwnd);
}

void WINAPI start(void)
{
    say("start (D7: the DX8 path)");
    tests();
    say("done: %d failure(s)", fails);
    ExitProcess(fails != 0);
}
