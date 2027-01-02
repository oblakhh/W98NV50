/* SPDX-License-Identifier: MIT */
/*
 * init.c - Direct3D in DDHALINFO and GetDriverInfo (hal32/design.md section
 * 10).
 *
 * The hand-off follows what a working Win9x HAL does (ref/vmhal9x, read
 * for the sequence, nothing copied): DDHALINFO carries flat 32-bit
 * pointers to the global driver data and the DX3 callback table, both in
 * this DLL's shared data; GetDriverInfo answers the D3D GUIDs.
 *
 * The DX7 caps (D3DHAL_GLOBALDRIVERDATA, D3DExtendedCaps) describe a
 * DX7 HAL device with hardware transform and lighting (D0-D6). D7: with
 * DDHALINFO_GETDRIVERINFO2 the runtime also asks GetDriverInfo2 and gets
 * DX8-level caps (D3DCAPS8 without shaders) and the DX8 format list; the
 * DX9 runtime runs DX9 applications on a DX8-level driver through its own
 * conversion (ref/vmhal9x does the same, README "DDI 8"). The DX8 caps are
 * the DX7 ones in the DX8 layout, plus what d3d8test checks (CLAUDE.md
 * rule 1: no shader versions, no multisample types).
 */
#include <stddef.h>
#include "d3d/d3d.h"

static D3DHAL_GLOBALDRIVERDATA gdd;
static D3DHAL_CALLBACKS        cb1;
static DDSURFACEDESC           texfmt[14];

/* ------------------------------------------------------------- caps */

static void primcaps(D3DPRIMCAPS *c)
{
    ZeroMemory(c, sizeof *c);
    c->dwSize = sizeof *c;
    c->dwMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW;
    /* ANISOTROPY and the MINF/MAGFANISOTROPIC filters, MaxAnisotropy 16
     * (extcaps): T9, backed by the aniso scenes of d3d8test and d3dtest
     * (1x..16x on a steep floor, MAXANISOTROPY 1 = trilinear) */
    /* DITHER: the 3D class has no dither control (none in rnndb or Mesa's
     * nv50), so the pixel programs dither into 16-bpp targets (4x4
     * ordered, shader/frontend/dither.c; 32-bpp targets ignore the state,
     * as NVIDIA's drivers of the time). Backed by d3dtest's `dither:`
     * lines (CLAUDE.md rule 1); drop it if one fails in the VM.
     * ZBIAS: a polygon offset (draw.c emit_rs), backed by d3d8test's
     * `ZBIAS` lines and d3dtest's (DX7 and IDirect3DDevice3); drop it
     * if one fails in the VM. */
    c->dwRasterCaps = D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE |
                      D3DPRASTERCAPS_MIPMAPLODBIAS | D3DPRASTERCAPS_ZFOG | D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ANISOTROPY |
                      D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZBIAS;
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
    /* TRANSPARENCY: COLORKEYENABLE discards stage 0's source-keyed texels
     * in the pixel programs (hal32/design.md "Colour keying"); backed by
     * d3dtest's `CK` lines and the DX6/DX5 colour key lines (CLAUDE.md
     * rule 1); drop it if one fails in the VM. Not COLORKEYBLEND (not
     * done). DX8 has no such bit (caps8 masks it). */
    /* PROJECTED: without it the DX8 runtime drops D3DTTFF_PROJECTED (and
     * the count: COUNT3|PROJECTED arrived as COUNT2) before the driver
     * sees it, and BumpWaves' water drew undivided (stripes, 2026-11-07).
     * The fixed-function programs divide by the last counted component
     * (shader/tests test_ff projected cases; d3d8test projected texgen) */
    c->dwTextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_POW2 |
                       D3DPTEXTURECAPS_CUBEMAP | D3DPTEXTURECAPS_PROJECTED | D3DPTEXTURECAPS_TRANSPARENCY;
    /* a P8 texture's copy is A8R8G8B8 in any case, so an alpha palette costs
     * nothing more (design.md 18 "Paletted textures"; d3dtest pal's alpha
     * scenes, d3d8test p8's alpha palette: CLAUDE.md rule 1) */
    if (hal_pal_on) c->dwTextureCaps |= D3DPTEXTURECAPS_ALPHAPALETTE;
    c->dwTextureFilterCaps = D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_LINEAR | D3DPTFILTERCAPS_MIPNEAREST |
                             D3DPTFILTERCAPS_MIPLINEAR | D3DPTFILTERCAPS_LINEARMIPNEAREST |
                             D3DPTFILTERCAPS_LINEARMIPLINEAR | D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR |
                             D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT |
                             D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MINFANISOTROPIC |
                             D3DPTFILTERCAPS_MAGFANISOTROPIC;
    /* dwTextureBlendCaps: the legacy render state TEXTUREMAPBLEND of the
     * DX5/DX6 interfaces (IDirect3DDevice2/3), which the HAL maps to
     * stage 0 (d3d/legacy.c). The values d3dtest's `L3`/`L2
     * TEXTUREMAPBLEND` lines compare with the RGB device (CLAUDE.md rule
     * 1); not DECALMASK / MODULATEMASK ("not supported" in the DX6 SDK,
     * drawn as DECAL / MODULATE, NOTE lines only). Drop a value whose
     * lines fail in the VM. The DX7 and DX8 interfaces use
     * dwTextureOpCaps. */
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
    /* 16 only: pre-DX7 games take their Z depth from here, and some clear
     * the Z buffer through a Lock every frame (Shadows of the Empire took
     * 32 of 16, 24 and 32; design.md section 14). Only a 16-bit one can be
     * locked, and every 16-bit Z buffer is Z32_FLOAT or the scaled 24-bit
     * buffer inside, so 16 costs no precision. DirectDraw's depths and the
     * ZPixelFormats list keep 24, 32 and the stencil format. */
    h->dwDeviceZBufferBitDepth = DDBD_16;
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
    /* L6V5U5: sampled through an X8L8V8U8 copy (the G92 reads its 5-bit
     * du/dv unsigned, docs/history/hardware-2026-12-13.md 2026-11-03; texture.c upload_conv);
     * backed by d3dtest's `bump` scenes (CLAUDE.md rule 1) */
    texformat(&texfmt[12], DDPF_BUMPDUDV | DDPF_BUMPLUMINANCE, 16, 0, 0x001F, 0x03E0, 0xFC00);
    /* P8, the last, so a game that takes the first format that fits keeps
     * what it took before, and only with PalTextures (design.md 18
     * "Paletted textures"; backed by d3dtest pal on the DX7, DX6 and DX5
     * interfaces, CLAUDE.md rule 1) */
    texformat(&texfmt[13], DDPF_RGB | DDPF_PALETTEINDEXED8, 8, 0, 0, 0, 0);
    gdd.dwNumTextureFormats = sizeof texfmt / sizeof texfmt[0] - (hal_pal_on ? 0 : 1);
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
    e->dwMaxAnisotropy = 16;            /* T9: TSC 7 << 20; d3d8test/d3dtest aniso */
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
    e->wMaxUserClipPlanes = 6;          /* CLIPDIST outputs of the vertex programs (D4) */
    e->wMaxVertexBlendMatrices = 0;     /* not tested yet */
    e->dwVertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_VERTEXFOG |
                                D3DVTXPCAPS_DIRECTIONALLIGHTS | D3DVTXPCAPS_POSITIONALLIGHTS |
                                D3DVTXPCAPS_LOCALVIEWER;
}

/* ------------------------------------------------- DX8 caps (D7) */

static void caps8(D3DCAPS8 *c)
{
    const D3DDEVICEDESC_V1 *h = &gdd.hwCaps;
    D3DHAL_D3DEXTENDEDCAPS e;
    extcaps(&e);
    ZeroMemory(c, sizeof *c);
    c->DeviceType = D3DDEVTYPE_HAL;
    c->Caps2 = D3DCAPS2_CANRENDERWINDOWED;
    if (hal_gamma()) c->Caps2 |= D3DCAPS2_FULLSCREENGAMMA;     /* hal32/design.md "9. Gamma"; `gammatest d3d8` */
    /* d3d8.dll derives PresentationIntervals from these two DirectDraw bits
     * in the driver's D3DCAPS8.Caps2, not from the field below and not from
     * DDHALINFO (its caps conversion at 0x410B12-0x410B32: ONE always,
     * ONE..FOUR with FLIPINTERVAL, IMMEDIATE with FLIPNOVSYNC; it masks
     * them out of the Caps2 applications see; docs/ddi/runtime.md 4,
     * 2026-11-15). Without them DX8 games got ONE only. */
    c->Caps2 |= DDCAPS2_FLIPNOVSYNC | DDCAPS2_FLIPINTERVAL;
    /* T3 (flip.c): the runtime turns IMMEDIATE into DDFLIP_NOVSYNC and
     * TWO..FOUR into DDFLIP_INTERVALn; `d3d8test present` measures the
     * rate of each under every vsync setting */
    c->PresentationIntervals = D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_TWO |
                               D3DPRESENT_INTERVAL_THREE | D3DPRESENT_INTERVAL_FOUR;
    c->DevCaps = h->dwDevCaps & ~(DWORD)D3DDEVCAPS_FLOATTLVERTEX;     /* a DX7 bit, undefined in DX8 */
    /* COLORWRITEENABLE and BLENDOP: render states the DX7 interface has no
     * caps bit for; d3d8test checks both */
    c->PrimitiveMiscCaps = h->dpcTriCaps.dwMiscCaps | D3DPMISCCAPS_COLORWRITEENABLE | D3DPMISCCAPS_BLENDOP;
    c->RasterCaps = h->dpcTriCaps.dwRasterCaps;
    c->ZCmpCaps = h->dpcTriCaps.dwZCmpCaps;
    c->SrcBlendCaps = h->dpcTriCaps.dwSrcBlendCaps;
    c->DestBlendCaps = h->dpcTriCaps.dwDestBlendCaps;
    c->AlphaCmpCaps = h->dpcTriCaps.dwAlphaCmpCaps;
    /* DX8 keeps only the Gouraud bits */
    c->ShadeCaps = h->dpcTriCaps.dwShadeCaps & (D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB |
                                                D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD);
    /* the DX7 bits keep their values; MIPMAP and CUBEMAP_POW2 are DX8's
     * names for what the DX7 device does (mipmaps, power-of-two cubes);
     * TRANSPARENCY (0x8) is not a DX8 bit: DX8 has no colour keying;
     * ALPHAPALETTE goes with P8 */
    c->TextureCaps = (h->dpcTriCaps.dwTextureCaps & ~(DWORD)(D3DPTEXTURECAPS_TRANSPARENCY |
                                                             (hal_pal_on == 2 ? 0 : D3DPTEXTURECAPS_ALPHAPALETTE))) | D3DPTEXTURECAPS_MIPMAP |
                     D3DPTEXTURECAPS_CUBEMAP_POW2 | D3DPTEXTURECAPS_MIPCUBEMAP;     /* d3d8test: cubes with two levels */
    /* sizes that are no powers of two with one level, CLAMP and no DXT, as
     * the cards of DirectX 8's day offer them: Halo makes a render target
     * texture of the screen's size and refuses to start without it.
     * d3d8test limits, the np2 scenes (CLAUDE.md rule 1). DX8 and DX9 only:
     * older games keep what they were tested with */
    c->TextureCaps |= D3DPTEXTURECAPS_NONPOW2CONDITIONAL;
    /* only the DX6+ filter bits (MINF/MIPF/MAGF), the DX5 ones are gone;
     * anisotropic on 2D textures (d3d8test aniso), not on cubes (no
     * scene samples a cube anisotropically) */
    c->TextureFilterCaps = h->dpcTriCaps.dwTextureFilterCaps &
                           (D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MIPFPOINT |
                            D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MAGFLINEAR |
                            D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC);
    c->CubeTextureFilterCaps = c->TextureFilterCaps & ~(DWORD)(D3DPTFILTERCAPS_MINFANISOTROPIC |
                                                               D3DPTFILTERCAPS_MAGFANISOTROPIC);
    c->TextureAddressCaps = h->dpcTriCaps.dwTextureAddressCaps;
    /* volume textures: powers of two with mip levels (d3d8test volume);
     * no anisotropy, no border */
    c->TextureCaps |= D3DPTEXTURECAPS_VOLUMEMAP | D3DPTEXTURECAPS_MIPVOLUMEMAP | D3DPTEXTURECAPS_VOLUMEMAP_POW2;
    c->VolumeTextureFilterCaps = c->CubeTextureFilterCaps;
    c->VolumeTextureAddressCaps = c->TextureAddressCaps & ~(DWORD)D3DPTADDRESSCAPS_BORDER;
    c->MaxVolumeExtent = D3D_MAX_VOLUME;
    c->LineCaps = D3DLINECAPS_TEXTURE | D3DLINECAPS_ZTEST | D3DLINECAPS_BLEND | D3DLINECAPS_ALPHACMP | D3DLINECAPS_FOG;
    c->MaxTextureWidth = e.dwMaxTextureWidth;
    c->MaxTextureHeight = e.dwMaxTextureHeight;
    c->MaxTextureRepeat = e.dwMaxTextureRepeat;
    c->MaxTextureAspectRatio = e.dwMaxTextureAspectRatio;
    c->MaxAnisotropy = e.dwMaxAnisotropy;
    c->MaxVertexW = e.dvMaxVertexW;
    c->StencilCaps = e.dwStencilCaps;
    /* PSIZE per vertex: d3d8test `points: PSIZE per vertex` (rule 1);
     * without it the runtime expands such points itself */
    c->FVFCaps = e.dwFVFCaps | D3DFVFCAPS_PSIZE;
    c->TextureOpCaps = e.dwTextureOpCaps;
    c->MaxTextureBlendStages = e.wMaxTextureBlendStages;
    c->MaxSimultaneousTextures = e.wMaxSimultaneousTextures;
    c->VertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_DIRECTIONALLIGHTS |
                              D3DVTXPCAPS_POSITIONALLIGHTS | D3DVTXPCAPS_LOCALVIEWER;
    c->MaxActiveLights = e.dwMaxActiveLights;
    c->MaxUserClipPlanes = e.wMaxUserClipPlanes;
    /* the hardware draws sizes and sprites (draw.c point_state); backed
     * by d3d8test's `points:` scenes (CLAUDE.md rule 1). 64: Mesa nv50's
     * max_point_size. 1.0 had the runtime expand every point to a quad
     * (3DMark2001 Point Sprites 12.0 MSprites/s) */
    c->MaxPointSize = D3D_MAX_POINT_SIZE;
    /* a draw copies the vertices it uses into one 4 MB ring segment
     * (dp2.c DRAW8_MAX_BYTES): 65535 primitives of a list stay below it
     * for strides up to 21 bytes, bigger ones are refused with a log line */
    c->MaxPrimitiveCount = 0xFFFF;
    c->MaxVertexIndex = 0xFFFFF;        /* > 0xFFFF: 32-bit indices (d3d8test draws index 70000) */
    c->MaxStreams = 16;                 /* declarations over streams (d3d8test, 2026-11-07); hardware has 16 arrays */
    c->MaxStreamStride = 256;
    /* phase 6: the compiler's sm1 front end and NV50 backend match the
     * CPU interpreter on the card for every fixture (make hw-test, phase 4
     * gate 2026-11-03), ps 1.4 included; the HAL's d3d8test shader scenes
     * are still to come (docs/history/plans/phase6-plan.md P1/P2). 256
     * constants: the constant buffer holds them and the fixtures address c255.
     * A 1.4 device runs every 1.x shader with registers in [-8, 8]. */
    c->VertexShaderVersion = D3DVS_VERSION(1, 1);
    c->MaxVertexShaderConst = 256;
    c->PixelShaderVersion = D3DPS_VERSION(1, 4);
    c->MaxPixelShaderValue = 8.0f;
}

/* The DX8 format list: DDPF_D3DFORMAT entries, the D3DFORMAT in dwFourCC
 * and what the format can be used for in dwOperations. Only formats the
 * DX7 path draws and samples (d3dtest; CLAUDE.md rule 1). */
#define OP_TEX      D3DFORMAT_OP_TEXTURE
#define OP_CUBE     D3DFORMAT_OP_CUBETEXTURE
#define OP_VOL      D3DFORMAT_OP_VOLUMETEXTURE
#define OP_TARGET   (D3DFORMAT_OP_OFFSCREEN_RENDERTARGET | D3DFORMAT_OP_SAME_FORMAT_RENDERTARGET | \
                     D3DFORMAT_OP_DISPLAYMODE | D3DFORMAT_OP_3DACCELERATION | D3DFORMAT_OP_OFFSCREENPLAIN)
#define OP_Z        (D3DFORMAT_OP_ZSTENCIL | D3DFORMAT_OP_ZSTENCIL_WITH_ARBITRARY_COLOR_DEPTH)
/* ms_flip / ms_blt: MultiSampleCaps.wFlipMSTypes / wBltMSTypes, the DX8
 * multisample types a target of the format takes
 * (docs/history/plans/fsaa-plan.md, CLAUDE.md rule 1: a bit goes in only after
 * `d3d8test fsaa` passes the type in the VM, F6). Bit n - 1 stands for
 * D3DMULTISAMPLE_n_SAMPLES (MS_BIT): measured 2026-11-10 (F5) with bits 2 and
 * 3 on R5G6B5, the runtime's CheckDeviceMultiSampleType answered yes for 3 and
 * 4, no for 2 (docs/history/hardware-2026-12-13.md). */
#define MS_NONE 0, 0
#define MS_BIT(n) ((WORD)(1u << ((n) - 1)))
/* the types `d3d8test fsaa` passes (explicit, full screen and windowed:
 * X8R8G8B8 with D16/D24X8/D24S8, R5G6B5 with D16, A8R8G8B8 back buffers
 * with D24S8 full screen and D16 windowed; 2026-11-10, F6) */
#define MS_CAPS (MS_BIT(2) | MS_BIT(4) | MS_BIT(8)), (MS_BIT(2) | MS_BIT(4) | MS_BIT(8))
/* the types `d3d8test fsaa` passes (explicit, full screen and windowed:
 * X8R8G8B8 with D16/D24X8/D24S8, R5G6B5 with D16, A8R8G8B8 back buffers
 * with D24S8 full screen and D16 windowed; 2026-11-10, F6) */
/* the types `d3d8test fsaa` passes (explicit, full screen and windowed:
 * X8R8G8B8 with D16/D24X8/D24S8, R5G6B5 with D16, A8R8G8B8 back buffers
 * with D24S8 full screen and D16 windowed; 2026-11-10, F6) */
static const struct { DWORD fmt, ops; WORD ms_flip, ms_blt; } fmt8[] = {
    /* cube maps with mip levels: the formats d3d8test's cube scenes check
     * (UT2003 refuses to start without mipmapped cubes, 2026-11-07) */
    { D3DFMT_X8R8G8B8, OP_TEX | OP_CUBE | OP_VOL | OP_TARGET, MS_CAPS },
    /* A8R8G8B8 render targets (textures too): the shadow draws BGRA8
     * (shadow.c); a display of X8R8G8B8 renders into it "up to alpha".
     * VolumeFog (DX8.1 SDK) renders depth into A8R8G8B8 textures */
    { D3DFMT_A8R8G8B8, OP_TEX | OP_CUBE | OP_VOL | D3DFORMAT_OP_OFFSCREENPLAIN | D3DFORMAT_OP_OFFSCREEN_RENDERTARGET |
                           D3DFORMAT_OP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET, MS_CAPS },
    { D3DFMT_R5G6B5, OP_TEX | OP_CUBE | OP_VOL | OP_TARGET, MS_CAPS },
    { D3DFMT_A1R5G5B5, OP_TEX | OP_CUBE | OP_VOL | D3DFORMAT_OP_OFFSCREENPLAIN, MS_NONE },
    { D3DFMT_A4R4G4B4, OP_TEX | OP_CUBE | OP_VOL | D3DFORMAT_OP_OFFSCREENPLAIN, MS_NONE },
    { D3DFMT_DXT1, OP_TEX | OP_CUBE | OP_VOL, MS_NONE },
    { D3DFMT_DXT2, OP_TEX | OP_CUBE | OP_VOL, MS_NONE },
    { D3DFMT_DXT3, OP_TEX | OP_CUBE | OP_VOL, MS_NONE },
    { D3DFMT_DXT4, OP_TEX | OP_CUBE | OP_VOL, MS_NONE },
    { D3DFMT_DXT5, OP_TEX | OP_CUBE | OP_VOL, MS_NONE },
    { D3DFMT_V8U8, OP_TEX | D3DFORMAT_OP_BUMPMAP, MS_NONE },
    { D3DFMT_L6V5U5, OP_TEX | D3DFORMAT_OP_BUMPMAP, MS_NONE },   /* an X8L8V8U8 copy (texture.c); d3d8test texbem */
    { D3DFMT_X8L8V8U8, OP_TEX | D3DFORMAT_OP_BUMPMAP, MS_NONE },
    { D3DFMT_Q8W8V8U8, OP_TEX | D3DFORMAT_OP_BUMPMAP, MS_NONE },  /* phase 6: signed normal maps (texture.c) */
    { D3DFMT_V16U16, OP_TEX | D3DFORMAT_OP_BUMPMAP, MS_NONE },
    { D3DFMT_D16, OP_Z, MS_CAPS },
    { D3DFMT_D24X8, OP_Z, MS_CAPS },
    { D3DFMT_D24S8, OP_Z, MS_CAPS },
    { D3DFMT_P8, OP_TEX, MS_NONE },     /* the last, only with PalTextures 2 (d3d8test p8) */
};
#define N_FMT8 (sizeof fmt8 / sizeof fmt8[0] - (hal_pal_on == 2 ? 0 : 1))

/* GetDriverInfo2 (GUID_GetDriverInfo2, DD_GETDRIVERINFO2DATA first in
 * lpvData). Every query is logged: which ones the 9x runtimes send is
 * docs/ddi/questions-settled.md 1-3. Unknown ones get DDERR_CURRENTLYNOTAVAIL
 * like vmhal9x's. */
static void driver_info2(LPDDHAL_GETDRIVERINFODATA d)
{
    DD_GETDRIVERINFO2DATA *q = (DD_GETDRIVERINFO2DATA *)d->lpvData;
    static DWORD logged[64];
    DWORD t = q->dwType, n = 0;
    d->ddRVal = DD_OK;
    switch (t) {
    case D3DGDI2_TYPE_DXVERSION:
        D3D_LOG("GetDriverInfo2 DXVERSION: runtime %lx", ((DD_DXVERSION *)q)->dwDXVersion);
        n = sizeof(DD_DXVERSION);
        break;
    case D3DGDI2_TYPE_GETD3DCAPS8: {
        /* the size wanted is the request's own dwExpectedSize (the DDK's
         * rule; the outer one equals it on the 9x runtime, 212, while NT
         * passes the stereo-mode size there) */
        D3DCAPS8 c;
        DWORD want = q->dwExpectedSize ? q->dwExpectedSize : d->dwExpectedSize;
        caps8(&c);
        n = want < sizeof c ? want : sizeof c;
        CopyMemory(d->lpvData, &c, n);
        break;
    }
    case D3DGDI2_TYPE_GETFORMATCOUNT:
        ((DD_GETFORMATCOUNTDATA *)q)->dwFormatCount = N_FMT8;
        n = sizeof(DD_GETFORMATCOUNTDATA);
        break;
    case D3DGDI2_TYPE_GETFORMAT: {
        DD_GETFORMATDATA *f = (DD_GETFORMATDATA *)q;
        if (f->dwFormatIndex >= N_FMT8) {
            d->ddRVal = DDERR_INVALIDPARAMS;
            break;
        }
        ZeroMemory(&f->format, sizeof f->format);
        f->format.dwSize = sizeof f->format;
        f->format.dwFlags = DDPF_D3DFORMAT;
        f->format.dwFourCC = fmt8[f->dwFormatIndex].fmt;
        f->format.dwOperations = fmt8[f->dwFormatIndex].ops;
        f->format.MultiSampleCaps.wFlipMSTypes = fmt8[f->dwFormatIndex].ms_flip;
        f->format.MultiSampleCaps.wBltMSTypes = fmt8[f->dwFormatIndex].ms_blt;
        n = sizeof(DD_GETFORMATDATA);
        break;
    }
    case D3DGDI2_TYPE_GETMULTISAMPLEQUALITYLEVELS: {
        /* docs/ddi/questions-settled.md 8: never seen on 9x so far; one
         * quality level per type we offer (the hardware has no quality knob) */
        DD_MULTISAMPLEQUALITYLEVELSDATA *m = (DD_MULTISAMPLEQUALITYLEVELSDATA *)q;
        m->QualityLevels = 1;
        n = sizeof(DD_MULTISAMPLEQUALITYLEVELSDATA);
        D3D_LOG("GetDriverInfo2 GETMULTISAMPLEQUALITYLEVELS: format %lu, %s, type %lu: 1 level", (DWORD)m->Format,
                m->bFlip ? "flip" : "blt", (DWORD)m->MSType);
        break;
    }
    default:
        d->ddRVal = DDERR_CURRENTLYNOTAVAIL;
        break;
    }
    d->dwActualSize = n;
    if (t < 64 && logged[t]++ < 2)
        D3D_LOG("GetDriverInfo2 type %lu (expected %lu): %s, %lu bytes", t, d->dwExpectedSize,
                d->ddRVal == DD_OK ? "answered" : "declined", n);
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
    } else if (IsEqualGUID(g, &GUID_GetDriverInfo2)) {
        /* the same GUID is the stereo mode query when the magic is absent */
        if (!d->lpvData || d->dwExpectedSize < sizeof(DD_GETDRIVERINFO2DATA) || !D3DGDI_IS_GDI2(d)) return 0;
        driver_info2(d);
        return 1;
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
