/*
 * init.c - Direct3D in DDHALINFO and GetDriverInfo (hal32/README.md D0).
 *
 * The hand-off follows what a working Win9x HAL does (ref/vmhal9x, read
 * for the sequence, nothing copied): DDHALINFO carries flat 32-bit
 * pointers to the global driver data and the DX3 callback table, both in
 * this DLL's shared data; GetDriverInfo answers the D3D GUIDs.
 *
 * D0 caps. The device is DX7-level without hardware transform and
 * lighting: the runtime then transforms and lights in software and sends
 * pre-transformed vertices (D2-D3 draw those; D4 adds T&L). No
 * DDHALINFO_GETDRIVERINFO2 yet, so DX8/DX9 caps are not asked for (D7).
 * What the caps promise is what phase 5 will implement; until a step's
 * check passes, a sample that uses it draws nothing. CLAUDE.md rule 1
 * (caps9.c) is about the DX9 caps, which D0 does not report.
 */
#include <stddef.h>
#include "d3d/d3d.h"

static D3DHAL_GLOBALDRIVERDATA gdd;
static D3DHAL_CALLBACKS        cb1;
static DDSURFACEDESC           texfmt[12];

/* ------------------------------------------------------------- caps */

static void primcaps(D3DPRIMCAPS *c)
{
    ZeroMemory(c, sizeof *c);
    c->dwSize = sizeof *c;
    c->dwMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW;
    c->dwRasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE |
                      D3DPRASTERCAPS_MIPMAPLODBIAS | D3DPRASTERCAPS_ZFOG | D3DPRASTERCAPS_WFOG;
    c->dwZCmpCaps = D3DPCMPCAPS_NEVER | D3DPCMPCAPS_LESS | D3DPCMPCAPS_EQUAL | D3DPCMPCAPS_LESSEQUAL |
                    D3DPCMPCAPS_GREATER | D3DPCMPCAPS_NOTEQUAL | D3DPCMPCAPS_GREATEREQUAL | D3DPCMPCAPS_ALWAYS;
    c->dwAlphaCmpCaps = c->dwZCmpCaps;
    c->dwSrcBlendCaps = D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCCOLOR | D3DPBLENDCAPS_INVSRCCOLOR |
                        D3DPBLENDCAPS_SRCALPHA | D3DPBLENDCAPS_INVSRCALPHA | D3DPBLENDCAPS_DESTALPHA |
                        D3DPBLENDCAPS_INVDESTALPHA | D3DPBLENDCAPS_DESTCOLOR | D3DPBLENDCAPS_INVDESTCOLOR |
                        D3DPBLENDCAPS_SRCALPHASAT | D3DPBLENDCAPS_BOTHSRCALPHA | D3DPBLENDCAPS_BOTHINVSRCALPHA;
    c->dwDestBlendCaps = c->dwSrcBlendCaps;
    c->dwShadeCaps = D3DPSHADECAPS_COLORFLATRGB | D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARFLATRGB |
                     D3DPSHADECAPS_SPECULARGOURAUDRGB | D3DPSHADECAPS_ALPHAFLATBLEND |
                     D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGFLAT | D3DPSHADECAPS_FOGGOURAUD;
    /* no D3DPTEXTURECAPS_TRANSPARENCY: colour-keyed textures are not done yet */
    c->dwTextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_POW2 |
                       D3DPTEXTURECAPS_CUBEMAP;
    c->dwTextureFilterCaps = D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_LINEAR | D3DPTFILTERCAPS_MIPNEAREST |
                             D3DPTFILTERCAPS_MIPLINEAR | D3DPTFILTERCAPS_LINEARMIPNEAREST |
                             D3DPTFILTERCAPS_LINEARMIPLINEAR | D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR |
                             D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT |
                             D3DPTFILTERCAPS_MAGFLINEAR;
    c->dwTextureBlendCaps = D3DPTBLENDCAPS_DECAL | D3DPTBLENDCAPS_MODULATE | D3DPTBLENDCAPS_DECALALPHA |
                            D3DPTBLENDCAPS_MODULATEALPHA | D3DPTBLENDCAPS_COPY | D3DPTBLENDCAPS_ADD;
    c->dwTextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP |
                              D3DPTADDRESSCAPS_BORDER | D3DPTADDRESSCAPS_INDEPENDENTUV;
}

static void texformat(DDSURFACEDESC *s, DWORD flags, DWORD bits, DWORD a, DWORD r, DWORD g, DWORD b)
{
    ZeroMemory(s, sizeof *s);
    s->dwSize = sizeof *s;
    s->dwFlags = DDSD_CAPS | DDSD_PIXELFORMAT;
    s->ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    s->ddpfPixelFormat.dwSize = sizeof(DDPIXELFORMAT);
    s->ddpfPixelFormat.dwFlags = flags;
    s->ddpfPixelFormat.dwRGBBitCount = bits;
    s->ddpfPixelFormat.dwRBitMask = r;
    s->ddpfPixelFormat.dwGBitMask = g;
    s->ddpfPixelFormat.dwBBitMask = b;
    s->ddpfPixelFormat.dwRGBAlphaBitMask = a;
}

static void fill_gdd(void)
{
    D3DDEVICEDESC_V1 *h = &gdd.hwCaps;
    DWORD i;
    ZeroMemory(&gdd, sizeof gdd);
    gdd.dwSize = sizeof gdd;
    h->dwSize = sizeof *h;
    h->dwFlags = D3DDD_COLORMODEL | D3DDD_DEVCAPS | D3DDD_TRICAPS | D3DDD_LINECAPS | D3DDD_DEVICERENDERBITDEPTH |
                 D3DDD_DEVICEZBUFFERBITDEPTH | D3DDD_TRANSFORMCAPS | D3DDD_LIGHTINGCAPS | D3DDD_BCLIPPING;
    h->dcmColorModel = D3DCOLOR_RGB;
    /* D4: transform and lighting through the fixed-function vertex
     * programs (the runtime then offers the T&L HAL device) */
    h->dwDevCaps = D3DDEVCAPS_FLOATTLVERTEX | D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                   D3DDEVCAPS_TEXTUREVIDEOMEMORY | D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_DRAWPRIMITIVES2 |
                   D3DDEVCAPS_DRAWPRIMITIVES2EX | D3DDEVCAPS_HWRASTERIZATION | D3DDEVCAPS_CANRENDERAFTERFLIP |
                   D3DDEVCAPS_HWTRANSFORMANDLIGHT;
    h->dtcTransformCaps.dwSize = sizeof h->dtcTransformCaps;
    h->dtcTransformCaps.dwCaps = D3DTRANSFORMCAPS_CLIP;
    h->bClipping = TRUE;
    h->dlcLightingCaps.dwSize = sizeof h->dlcLightingCaps;
    h->dlcLightingCaps.dwCaps = D3DLIGHTCAPS_POINT | D3DLIGHTCAPS_SPOT | D3DLIGHTCAPS_DIRECTIONAL;
    h->dlcLightingCaps.dwLightingModel = D3DLIGHTINGMODEL_RGB;
    h->dlcLightingCaps.dwNumLights = 8;
    primcaps(&h->dpcTriCaps);
    primcaps(&h->dpcLineCaps);
    h->dwDeviceRenderBitDepth = DDBD_16 | DDBD_32;
    h->dwDeviceZBufferBitDepth = DDBD_16 | DDBD_24 | DDBD_32;
    gdd.dwNumVertices = 0;              /* DrawPrimitives2 drivers */
    gdd.dwNumClipVertices = 0;
    texformat(&texfmt[0], DDPF_RGB | DDPF_ALPHAPIXELS, 32, 0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF);
    texformat(&texfmt[1], DDPF_RGB, 32, 0, 0x00FF0000, 0x0000FF00, 0x000000FF);
    texformat(&texfmt[2], DDPF_RGB, 16, 0, 0xF800, 0x07E0, 0x001F);
    texformat(&texfmt[3], DDPF_RGB | DDPF_ALPHAPIXELS, 16, 0x8000, 0x7C00, 0x03E0, 0x001F);
    texformat(&texfmt[4], DDPF_RGB | DDPF_ALPHAPIXELS, 16, 0xF000, 0x0F00, 0x00F0, 0x000F);
    for (i = 0; i < 5; i++) {           /* DXT1-5 */
        texformat(&texfmt[5 + i], DDPF_FOURCC, 0, 0, 0, 0, 0);
        texfmt[5 + i].ddpfPixelFormat.dwFourCC = MAKEFOURCC('D', 'X', 'T', '1' + i);
    }
    /* bump maps: du, dv (and luminance) masks in the RGB mask fields */
    texformat(&texfmt[10], DDPF_BUMPDUDV, 16, 0, 0x00FF, 0xFF00, 0);
    texformat(&texfmt[11], DDPF_BUMPDUDV | DDPF_BUMPLUMINANCE, 32, 0, 0x00FF, 0xFF00, 0x00FF0000);
    /* not L6V5U5: read unsigned by the G92 (STATUS.md 2026-11-03) */
    gdd.dwNumTextureFormats = sizeof texfmt / sizeof texfmt[0];
    gdd.lpTextureFormats = texfmt;
}

static void extcaps(D3DHAL_D3DEXTENDEDCAPS *e)
{
    ZeroMemory(e, sizeof *e);
    e->dwSize = sizeof *e;
    e->dwMinTextureWidth = e->dwMinTextureHeight = 1;
    e->dwMaxTextureWidth = e->dwMaxTextureHeight = 4096;
    e->dwMinStippleWidth = e->dwMaxStippleWidth = e->dwMinStippleHeight = e->dwMaxStippleHeight = 0;
    e->dwMaxTextureRepeat = 8192;
    e->dwMaxTextureAspectRatio = 4096;
    e->dwMaxAnisotropy = 1;
    /* no guard band yet: the runtime clips */
    e->dwStencilCaps = D3DSTENCILCAPS_KEEP | D3DSTENCILCAPS_ZERO | D3DSTENCILCAPS_REPLACE | D3DSTENCILCAPS_INCRSAT |
                       D3DSTENCILCAPS_DECRSAT | D3DSTENCILCAPS_INVERT | D3DSTENCILCAPS_INCR | D3DSTENCILCAPS_DECR;
    e->dwFVFCaps = 8;                   /* texture coordinate sets */
    e->dwTextureOpCaps = D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_SELECTARG2 |
                         D3DTEXOPCAPS_MODULATE | D3DTEXOPCAPS_MODULATE2X | D3DTEXOPCAPS_MODULATE4X |
                         D3DTEXOPCAPS_ADD | D3DTEXOPCAPS_ADDSIGNED | D3DTEXOPCAPS_ADDSIGNED2X | D3DTEXOPCAPS_SUBTRACT |
                         D3DTEXOPCAPS_ADDSMOOTH | D3DTEXOPCAPS_BLENDDIFFUSEALPHA | D3DTEXOPCAPS_BLENDTEXTUREALPHA |
                         D3DTEXOPCAPS_BLENDFACTORALPHA | D3DTEXOPCAPS_BLENDTEXTUREALPHAPM |
                         D3DTEXOPCAPS_BLENDCURRENTALPHA | D3DTEXOPCAPS_MODULATEALPHA_ADDCOLOR |
                         D3DTEXOPCAPS_MODULATECOLOR_ADDALPHA | D3DTEXOPCAPS_MODULATEINVALPHA_ADDCOLOR |
                         D3DTEXOPCAPS_MODULATEINVCOLOR_ADDALPHA | D3DTEXOPCAPS_DOTPRODUCT3 |
                         D3DTEXOPCAPS_BUMPENVMAP | D3DTEXOPCAPS_BUMPENVMAPLUMINANCE;
    e->wMaxTextureBlendStages = 8;
    e->wMaxSimultaneousTextures = 8;
    e->dwMaxActiveLights = 8;           /* D4 */
    e->dvMaxVertexW = 1e10f;
    e->wMaxUserClipPlanes = 0;          /* the vertex programs have no clip distances (FF.md gaps) */
    e->wMaxVertexBlendMatrices = 0;     /* not tested yet */
    e->dwVertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_VERTEXFOG |
                                D3DVTXPCAPS_DIRECTIONALLIGHTS | D3DVTXPCAPS_POSITIONALLIGHTS |
                                D3DVTXPCAPS_LOCALVIEWER;
}

void d3d_fill_halinfo(DDHALINFO *hi)
{
    fill_gdd();
    ZeroMemory(&cb1, sizeof cb1);
    cb1.dwSize = sizeof cb1;
    cb1.ContextCreate = ContextCreate32;
    cb1.ContextDestroy = ContextDestroy32;
    cb1.ContextDestroyAll = ContextDestroyAll32;
    hi->lpD3DGlobalDriverData = (ULONG_PTR)&gdd;
    hi->lpD3DHALCallbacks = (ULONG_PTR)&cb1;
    hi->ddCaps.dwCaps |= DDCAPS_3D;
    hi->ddCaps.ddsCaps.dwCaps |= DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER | DDSCAPS_MIPMAP;
    hi->ddCaps.dwZBufferBitDepths = DDBD_16 | DDBD_24 | DDBD_32;
}

/* ------------------------------------------------------- GetDriverInfo */

/* the runtime's parser for tokens we do not know, per process (it lives
 * in the runtime's DLL, which each process maps itself) */
#define MAX_PARSERS 32
static struct { DWORD pid; PFND3DPARSEUNKNOWNCOMMAND fn; } parsers[MAX_PARSERS];

PFND3DPARSEUNKNOWNCOMMAND d3d_parse_unknown(void)
{
    DWORD pid = GetCurrentProcessId(), i;
    for (i = 0; i < MAX_PARSERS; i++)
        if (parsers[i].pid == pid) return parsers[i].fn;
    return NULL;
}

static void set_parser(PFND3DPARSEUNKNOWNCOMMAND fn)
{
    DWORD pid = GetCurrentProcessId(), i, freei = MAX_PARSERS;
    for (i = 0; i < MAX_PARSERS; i++) {
        if (parsers[i].pid == pid) { parsers[i].fn = fn; return; }
        if (!parsers[i].pid && freei == MAX_PARSERS) freei = i;
    }
    if (freei == MAX_PARSERS) freei = pid % MAX_PARSERS;     /* recycle: dead processes leave theirs */
    parsers[freei].pid = pid;
    parsers[freei].fn = fn;
}

static void reply(LPDDHAL_GETDRIVERINFODATA d, const void *data, DWORD size)
{
    CopyMemory(d->lpvData, data, d->dwExpectedSize < size ? d->dwExpectedSize : size);
    d->dwActualSize = size;
    d->ddRVal = DD_OK;
}

int d3d_get_driver_info(LPDDHAL_GETDRIVERINFODATA d)
{
    const GUID *g = &d->guidInfo;
    if (IsEqualGUID(g, &GUID_DDMoreSurfaceCaps)) {
        /* the DDSCAPS2 bits DirectDraw lets an application ask of us: cube
         * maps (D3). One heap-restriction entry per heap follows; with no
         * heaps (vmiData.dwNumHeaps 0) the reply is dwSize and ddsCapsMore
         * only, 16 bytes, which is what DirectDraw expects: a 40-byte reply
         * made it drop the hardware driver (DDERR_NODIRECTDRAWHW, seen
         * 2026-11-03) */
        DDMORESURFACECAPS m;
        DWORD size = (DWORD)offsetof(DDMORESURFACECAPS, ddsExtendedHeapRestrictions);
        ZeroMemory(&m, sizeof m);
        m.dwSize = size;
        m.ddsCapsMore.dwCaps2 = DDSCAPS2_CUBEMAP;
        reply(d, &m, size);
        D3D_LOG("GetDriverInfo DDMoreSurfaceCaps: cube maps (expected %lu, actual %lu)", d->dwExpectedSize, size);
        return 1;
    } else if (IsEqualGUID(g, &GUID_D3DCallbacks2)) {
        D3DHAL_CALLBACKS2 c;
        ZeroMemory(&c, sizeof c);
        c.dwSize = sizeof c;
        c.dwFlags = D3DHAL2_CB32_SETRENDERTARGET | D3DHAL2_CB32_CLEAR;
        c.SetRenderTarget = SetRenderTarget32;
        c.Clear = Clear32;
        reply(d, &c, sizeof c);
    } else if (IsEqualGUID(g, &GUID_D3DCallbacks3)) {
        D3DHAL_CALLBACKS3 c;
        ZeroMemory(&c, sizeof c);
        c.dwSize = sizeof c;
        c.dwFlags = D3DHAL3_CB32_CLEAR2 | D3DHAL3_CB32_VALIDATETEXTURESTAGESTATE | D3DHAL3_CB32_DRAWPRIMITIVES2;
        c.Clear2 = Clear2_32;
        c.ValidateTextureStageState = ValidateTextureStageState32;
        c.DrawPrimitives2 = DrawPrimitives2_32;
        reply(d, &c, sizeof c);
    } else if (IsEqualGUID(g, &GUID_D3DExtendedCaps)) {
        D3DHAL_D3DEXTENDEDCAPS e;
        extcaps(&e);
        /* the runtime asks for the size of the version it knows */
        if (d->dwExpectedSize && d->dwExpectedSize < sizeof e) e.dwSize = d->dwExpectedSize;
        reply(d, &e, e.dwSize);
    } else if (IsEqualGUID(g, &GUID_ZPixelFormats)) {
        /* a DWORD count, then the formats: Z16, Z24 in 32 bits, Z24S8 */
        struct { DWORD n; DDPIXELFORMAT f[3]; } z;
        DWORD i;
        ZeroMemory(&z, sizeof z);
        z.n = 3;
        for (i = 0; i < 3; i++) {
            z.f[i].dwSize = sizeof(DDPIXELFORMAT);
            z.f[i].dwFlags = DDPF_ZBUFFER;
        }
        z.f[0].dwZBufferBitDepth = 16;
        z.f[0].dwZBitMask = 0xFFFF;
        z.f[1].dwZBufferBitDepth = 32;
        z.f[1].dwZBitMask = 0x00FFFFFF;
        z.f[2].dwFlags |= DDPF_STENCILBUFFER;
        z.f[2].dwZBufferBitDepth = 32;
        z.f[2].dwStencilBitDepth = 8;
        z.f[2].dwZBitMask = 0x00FFFFFF;
        z.f[2].dwStencilBitMask = 0xFF000000;
        reply(d, &z, sizeof z);
    } else if (IsEqualGUID(g, &GUID_D3DParseUnknownCommandCallback)) {
        set_parser((PFND3DPARSEUNKNOWNCOMMAND)d->lpvData);
        d->dwActualSize = 0;
        d->ddRVal = DD_OK;
    } else if (IsEqualGUID(g, &GUID_Miscellaneous2Callbacks)) {
        DDHAL_DDMISCELLANEOUS2CALLBACKS m;
        ZeroMemory(&m, sizeof m);
        m.dwSize = sizeof m;
        m.dwFlags = DDHAL_MISC2CB32_CREATESURFACEEX | DDHAL_MISC2CB32_GETDRIVERSTATE | DDHAL_MISC2CB32_DESTROYDDLOCAL;
        m.CreateSurfaceEx = CreateSurfaceEx32;
        m.GetDriverState = GetDriverState32;
        m.DestroyDDLocal = DestroyDDLocal32;
        reply(d, &m, sizeof m);
    } else {
        return 0;
    }
    D3D_LOG("GetDriverInfo %08lx: D3D answered (expected %lu, actual %lu)", g->Data1, d->dwExpectedSize,
            d->dwActualSize);
    return 1;
}
