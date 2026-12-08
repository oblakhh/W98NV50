/*
 * d3dlegacy9x.h - DirectX 3..8 public declarations that the Direct3D DDI
 * still uses but that are not part of the DirectX 9 type world
 * (<d3d9types.h>/<d3d9caps.h>), because <d3dtypes.h>/<d3dcaps.h> and
 * <d3d8types.h> cannot be included together with <d3d9types.h>.
 *
 * Part of W98NV50 (MIT license). Names and values are the public DirectX
 * interface; they were written down independently and are checked
 * value-by-value against MinGW's <d3dtypes.h>, <d3dcaps.h> and
 * <d3d8types.h> by `make ddi-check` (each reference in its own translation
 * unit). See hal32/ddi/SOURCES.md.
 *
 * Only names that do not exist in the DX9 headers are defined here; where
 * DX7 and DX9 share a name (D3DPRIMITIVETYPE, D3DMATRIX, D3DCOLORVALUE,
 * D3DRS_ZENABLE == D3DRENDERSTATE_ZENABLE, ...) the DX9 definition is used
 * and its value is identical.
 */
#ifndef NV_D3DLEGACY9X_H
#define NV_D3DLEGACY9X_H

#include "ddi9x_base.h"

DDI_EXTERN_C_BEGIN

/* ------------------------------------------------------------------ */
/* DX3..DX7 basic types                                                */
/* ------------------------------------------------------------------ */
typedef float D3DVALUE, *LPD3DVALUE;
typedef DWORD D3DCOLORMODEL;
typedef DWORD D3DTEXTUREHANDLE, *LPD3DTEXTUREHANDLE;
typedef D3DRECT *LPD3DRECT;        /* d3d9types.h has no pointer typedef */

#define D3DCOLOR_MONO   1
#define D3DCOLOR_RGB    2

/* DX3 vertex types (D3DHAL_CALLBACKS2 DrawOnePrimitive etc.) */
typedef enum _D3DVERTEXTYPE {
    D3DVT_VERTEX      = 1,
    D3DVT_LVERTEX     = 2,
    D3DVT_TLVERTEX    = 3,
    D3DVT_FORCE_DWORD = 0x7fffffff
} D3DVERTEXTYPE;

/* DX3 execute-buffer instructions (D3DINSTRUCTION's bOpcode). The runtime
 * hands an IDirect3DDevice's execute buffer to DrawPrimitives2 with its
 * instructions (D3DHALDP2_EXECUTEBUFFER): POINT, LINE, TRIANGLE and
 * STATERENDER have the numbers and layouts of the DP2 tokens POINTS,
 * INDEXEDLINELIST, INDEXEDTRIANGLELIST and RENDERSTATE, and EXIT (11), a
 * number no DP2 token has, ends the buffer (hal32/design.md section 24). */
typedef enum _D3DOPCODE {
    D3DOP_POINT           = 1,
    D3DOP_LINE            = 2,
    D3DOP_TRIANGLE        = 3,
    D3DOP_MATRIXLOAD      = 4,
    D3DOP_MATRIXMULTIPLY  = 5,
    D3DOP_STATETRANSFORM  = 6,
    D3DOP_STATELIGHT      = 7,
    D3DOP_STATERENDER     = 8,
    D3DOP_PROCESSVERTICES = 9,
    D3DOP_TEXTURELOAD     = 10,
    D3DOP_EXIT            = 11,
    D3DOP_BRANCHFORWARD   = 12,
    D3DOP_SPAN            = 13,
    D3DOP_SETSTATUS       = 14,
    D3DOP_FORCE_DWORD     = 0x7fffffff
} D3DOPCODE;

/* Pre-transformed, lit vertex (DX3..DX7). The DDK puts every member in a
 * union with a dv... or dc... alias; only the short names are declared here (a
 * struct made only of anonymous unions is not valid C99). */
typedef struct _D3DTLVERTEX {
    D3DVALUE sx;
    D3DVALUE sy;
    D3DVALUE sz;
    D3DVALUE rhw;
    D3DCOLOR color;
    D3DCOLOR specular;
    D3DVALUE tu;
    D3DVALUE tv;
} D3DTLVERTEX, *LPD3DTLVERTEX;

/* Homogeneous vertex used by the HEL clipper (DX3..DX7). */
typedef struct _D3DHVERTEX {
    DWORD dwFlags;
    D3DVALUE hx;
    D3DVALUE hy;
    D3DVALUE hz;
} D3DHVERTEX, *LPD3DHVERTEX;

/* DX7 light; layout identical to D3DLIGHT9. Light types 4 and 5 are
 * DX3-era only. */
typedef struct _D3DLIGHT7 {
    D3DLIGHTTYPE  dltType;
    D3DCOLORVALUE dcvDiffuse;
    D3DCOLORVALUE dcvSpecular;
    D3DCOLORVALUE dcvAmbient;
    D3DVECTOR     dvPosition;
    D3DVECTOR     dvDirection;
    D3DVALUE      dvRange;
    D3DVALUE      dvFalloff;
    D3DVALUE      dvAttenuation0;
    D3DVALUE      dvAttenuation1;
    D3DVALUE      dvAttenuation2;
    D3DVALUE      dvTheta;
    D3DVALUE      dvPhi;
} D3DLIGHT7, *LPD3DLIGHT7;

#define D3DLIGHT_PARALLELPOINT  ((D3DLIGHTTYPE)4)
#define D3DLIGHT_GLSPOT         ((D3DLIGHTTYPE)5)

/* DX7 material; layout identical to D3DMATERIAL9. Only the dcv... and dv...
 * names of the DDK's unions are declared (see D3DTLVERTEX). */
typedef struct _D3DMATERIAL7 {
    D3DCOLORVALUE dcvDiffuse;
    D3DCOLORVALUE dcvAmbient;
    D3DCOLORVALUE dcvSpecular;
    D3DCOLORVALUE dcvEmissive;
    D3DVALUE      dvPower;
} D3DMATERIAL7, *LPD3DMATERIAL7;

/* ------------------------------------------------------------------ */
/* DX3..DX7 capability structures (inside D3DDEVICEDESC_V1)            */
/* ------------------------------------------------------------------ */
typedef struct _D3DTRANSFORMCAPS {
    DWORD dwSize;
    DWORD dwCaps;               /* D3DTRANSFORMCAPS_* */
} D3DTRANSFORMCAPS, *LPD3DTRANSFORMCAPS;

typedef struct _D3DLIGHTINGCAPS {
    DWORD dwSize;
    DWORD dwCaps;               /* D3DLIGHTCAPS_* */
    DWORD dwLightingModel;      /* D3DLIGHTINGMODEL_* */
    DWORD dwNumLights;
} D3DLIGHTINGCAPS, *LPD3DLIGHTINGCAPS;

typedef struct _D3DPrimCaps {
    DWORD dwSize;
    DWORD dwMiscCaps;           /* D3DPMISCCAPS_* */
    DWORD dwRasterCaps;         /* D3DPRASTERCAPS_* */
    DWORD dwZCmpCaps;           /* D3DPCMPCAPS_* */
    DWORD dwSrcBlendCaps;       /* D3DPBLENDCAPS_* */
    DWORD dwDestBlendCaps;
    DWORD dwAlphaCmpCaps;
    DWORD dwShadeCaps;          /* D3DPSHADECAPS_* */
    DWORD dwTextureCaps;        /* D3DPTEXTURECAPS_* */
    DWORD dwTextureFilterCaps;  /* D3DPTFILTERCAPS_* */
    DWORD dwTextureBlendCaps;   /* D3DPTBLENDCAPS_* */
    DWORD dwTextureAddressCaps; /* D3DPTADDRESSCAPS_* */
    DWORD dwStippleWidth;
    DWORD dwStippleHeight;
} D3DPRIMCAPS, *LPD3DPRIMCAPS;

#define D3DTRANSFORMCAPS_CLIP                      0x00000001L
#define D3DDEBCAPS_MEM (D3DDEBCAPS_SYSTEMMEMORY | D3DDEBCAPS_VIDEOMEMORY)

/* Caps bits that exist only in <d3dcaps.h> (DX3..DX7). Bits with the same
 * name in <d3d9caps.h> come from there and have the same value. */
#define D3DDD_BCLIPPING                            0x00000010L
#define D3DDD_COLORMODEL                           0x00000001L
#define D3DDD_DEVCAPS                              0x00000002L
#define D3DDD_DEVICERENDERBITDEPTH                 0x00000080L
#define D3DDD_DEVICEZBUFFERBITDEPTH                0x00000100L
#define D3DDD_LIGHTINGCAPS                         0x00000008L
#define D3DDD_LINECAPS                             0x00000020L
#define D3DDD_MAXVERTEXCOUNT                       0x00000400L
#define D3DDD_TRANSFORMCAPS                        0x00000004L
#define D3DDD_TRICAPS                              0x00000040L
#define D3DDEBCAPS_SYSTEMMEMORY                    0x00000001L
#define D3DDEBCAPS_VIDEOMEMORY                     0x00000002L
#define D3DDEB_CAPS                                0x00000002L
#define D3DDEB_LPDATA                              0x00000004L
#define D3DDEVCAPS_FLOATTLVERTEX                   0x00000001L
#define D3DDEVCAPS_SORTDECREASINGZ                 0x00000004L
#define D3DDEVCAPS_SORTEXACT                       0x00000008L
#define D3DDEVCAPS_SORTINCREASINGZ                 0x00000002L
#define D3DLIGHTCAPS_DIRECTIONAL                   0x00000004L
#define D3DLIGHTCAPS_GLSPOT                        0x00000010L
#define D3DLIGHTCAPS_PARALLELPOINT                 0x00000008L
#define D3DLIGHTCAPS_POINT                         0x00000001L
#define D3DLIGHTCAPS_SPOT                          0x00000002L
#define D3DLIGHTINGMODEL_MONO                      0x00000002L
#define D3DLIGHTINGMODEL_RGB                       0x00000001L
#define D3DPMISCCAPS_CONFORMANT                    0x00000008L
#define D3DPMISCCAPS_MASKPLANES                    0x00000001L
#define D3DPRASTERCAPS_ANTIALIASSORTDEPENDENT      0x00000400L
#define D3DPRASTERCAPS_ANTIALIASSORTINDEPENDENT    0x00000800L
#define D3DPRASTERCAPS_ROP2                        0x00000002L
#define D3DPRASTERCAPS_STIPPLE                     0x00000200L
#define D3DPRASTERCAPS_SUBPIXEL                    0x00000020L
#define D3DPRASTERCAPS_SUBPIXELX                   0x00000040L
#define D3DPRASTERCAPS_TRANSLUCENTSORTINDEPENDENT  0x00080000L
#define D3DPRASTERCAPS_XOR                         0x00000004L
#define D3DPSHADECAPS_ALPHAFLATBLEND               0x00001000L
#define D3DPSHADECAPS_ALPHAFLATSTIPPLED            0x00002000L
#define D3DPSHADECAPS_ALPHAGOURAUDSTIPPLED         0x00008000L
#define D3DPSHADECAPS_ALPHAPHONGBLEND              0x00010000L
#define D3DPSHADECAPS_ALPHAPHONGSTIPPLED           0x00020000L
#define D3DPSHADECAPS_COLORFLATMONO                0x00000001L
#define D3DPSHADECAPS_COLORFLATRGB                 0x00000002L
#define D3DPSHADECAPS_COLORGOURAUDMONO             0x00000004L
#define D3DPSHADECAPS_COLORPHONGMONO               0x00000010L
#define D3DPSHADECAPS_COLORPHONGRGB                0x00000020L
#define D3DPSHADECAPS_FOGFLAT                      0x00040000L
#define D3DPSHADECAPS_FOGPHONG                     0x00100000L
#define D3DPSHADECAPS_SPECULARFLATMONO             0x00000040L
#define D3DPSHADECAPS_SPECULARFLATRGB              0x00000080L
#define D3DPSHADECAPS_SPECULARGOURAUDMONO          0x00000100L
#define D3DPSHADECAPS_SPECULARPHONGMONO            0x00000400L
#define D3DPSHADECAPS_SPECULARPHONGRGB             0x00000800L
#define D3DPTBLENDCAPS_ADD                         0x00000080L
#define D3DPTBLENDCAPS_COPY                        0x00000040L
#define D3DPTBLENDCAPS_DECAL                       0x00000001L
#define D3DPTBLENDCAPS_DECALALPHA                  0x00000004L
#define D3DPTBLENDCAPS_DECALMASK                   0x00000010L
#define D3DPTBLENDCAPS_MODULATE                    0x00000002L
#define D3DPTBLENDCAPS_MODULATEALPHA               0x00000008L
#define D3DPTBLENDCAPS_MODULATEMASK                0x00000020L
#define D3DPTEXTURECAPS_BORDER                     0x00000010L
#define D3DPTEXTURECAPS_COLORKEYBLEND              0x00001000L
#define D3DPTEXTURECAPS_TRANSPARENCY               0x00000008L
#define D3DPTFILTERCAPS_LINEAR                     0x00000002L
#define D3DPTFILTERCAPS_LINEARMIPLINEAR            0x00000020L
#define D3DPTFILTERCAPS_LINEARMIPNEAREST           0x00000010L
#define D3DPTFILTERCAPS_MIPLINEAR                  0x00000008L
#define D3DPTFILTERCAPS_MIPNEAREST                 0x00000004L
#define D3DPTFILTERCAPS_NEAREST                    0x00000001L
#define D3DVTXPCAPS_VERTEXFOG                      0x00000004L

/* ------------------------------------------------------------------ */
/* DX3..DX7 render state values                                        */
/* ------------------------------------------------------------------ */

/* Render states that DX7-and-older runtimes can send in D3DDP2OP_RENDERSTATE
 * and that have no D3DRS_ name in <d3d9types.h>. The others share their
 * number with the D3DRS_ name of the same suffix. */
#define D3DRENDERSTATE_TEXTUREHANDLE        ((D3DRENDERSTATETYPE)1)
#define D3DRENDERSTATE_ANTIALIAS            ((D3DRENDERSTATETYPE)2)
#define D3DRENDERSTATE_TEXTUREADDRESS       ((D3DRENDERSTATETYPE)3)
#define D3DRENDERSTATE_TEXTUREPERSPECTIVE   ((D3DRENDERSTATETYPE)4)
#define D3DRENDERSTATE_WRAPU                ((D3DRENDERSTATETYPE)5)
#define D3DRENDERSTATE_WRAPV                ((D3DRENDERSTATETYPE)6)
#define D3DRENDERSTATE_LINEPATTERN          ((D3DRENDERSTATETYPE)10)
#define D3DRENDERSTATE_MONOENABLE           ((D3DRENDERSTATETYPE)11)
#define D3DRENDERSTATE_ROP2                 ((D3DRENDERSTATETYPE)12)
#define D3DRENDERSTATE_PLANEMASK            ((D3DRENDERSTATETYPE)13)
#define D3DRENDERSTATE_TEXTUREMAG           ((D3DRENDERSTATETYPE)17)
#define D3DRENDERSTATE_TEXTUREMIN           ((D3DRENDERSTATETYPE)18)
#define D3DRENDERSTATE_TEXTUREMAPBLEND      ((D3DRENDERSTATETYPE)21)
#define D3DRENDERSTATE_ZVISIBLE             ((D3DRENDERSTATETYPE)30)
#define D3DRENDERSTATE_SUBPIXEL             ((D3DRENDERSTATETYPE)31)
#define D3DRENDERSTATE_SUBPIXELX            ((D3DRENDERSTATETYPE)32)
#define D3DRENDERSTATE_STIPPLEDALPHA        ((D3DRENDERSTATETYPE)33)
#define D3DRENDERSTATE_STIPPLEENABLE        ((D3DRENDERSTATETYPE)39)
#define D3DRENDERSTATE_EDGEANTIALIAS        ((D3DRENDERSTATETYPE)40)
#define D3DRENDERSTATE_COLORKEYENABLE       ((D3DRENDERSTATETYPE)41)
#define D3DRENDERSTATE_BORDERCOLOR          ((D3DRENDERSTATETYPE)43)
#define D3DRENDERSTATE_TEXTUREADDRESSU      ((D3DRENDERSTATETYPE)44)
#define D3DRENDERSTATE_TEXTUREADDRESSV      ((D3DRENDERSTATETYPE)45)
#define D3DRENDERSTATE_MIPMAPLODBIAS        ((D3DRENDERSTATETYPE)46)
#define D3DRENDERSTATE_ZBIAS                ((D3DRENDERSTATETYPE)47)
#define D3DRENDERSTATE_ANISOTROPY           ((D3DRENDERSTATETYPE)49)
#define D3DRENDERSTATE_FLUSHBATCH           ((D3DRENDERSTATETYPE)50)
#define D3DRENDERSTATE_TRANSLUCENTSORTINDEPENDENT ((D3DRENDERSTATETYPE)51)
#define D3DRENDERSTATE_STIPPLEPATTERN00     ((D3DRENDERSTATETYPE)64)
#define D3DRENDERSTATE_STIPPLEPATTERN31     ((D3DRENDERSTATETYPE)95)
#define D3DRENDERSTATE_STIPPLEPATTERN(n)    ((D3DRENDERSTATETYPE)(64 + (n)))
#define D3DRENDERSTATE_EXTENTS              ((D3DRENDERSTATETYPE)138)
#define D3DRENDERSTATE_COLORKEYBLENDENABLE  ((D3DRENDERSTATETYPE)144)

/* Values of D3DRENDERSTATE_TEXTUREMAPBLEND. */
typedef enum _D3DTEXTUREBLEND {
    D3DTBLEND_DECAL         = 1,
    D3DTBLEND_MODULATE      = 2,
    D3DTBLEND_DECALALPHA    = 3,
    D3DTBLEND_MODULATEALPHA = 4,
    D3DTBLEND_DECALMASK     = 5,
    D3DTBLEND_MODULATEMASK  = 6,
    D3DTBLEND_COPY          = 7,
    D3DTBLEND_ADD           = 8,
    D3DTBLEND_FORCE_DWORD   = 0x7fffffff
} D3DTEXTUREBLEND;

/* Values of D3DRENDERSTATE_TEXTUREMAG / TEXTUREMIN. */
typedef enum _D3DTEXTUREFILTER {
    D3DFILTER_NEAREST          = 1,
    D3DFILTER_LINEAR           = 2,
    D3DFILTER_MIPNEAREST       = 3,
    D3DFILTER_MIPLINEAR        = 4,
    D3DFILTER_LINEARMIPNEAREST = 5,
    D3DFILTER_LINEARMIPLINEAR  = 6,
    D3DFILTER_FORCE_DWORD      = 0x7fffffff
} D3DTEXTUREFILTER;

/* Values of D3DRENDERSTATE_ANTIALIAS. */
typedef enum _D3DANTIALIASMODE {
    D3DANTIALIAS_NONE            = 0,
    D3DANTIALIAS_SORTDEPENDENT   = 1,
    D3DANTIALIAS_SORTINDEPENDENT = 2,
    D3DANTIALIAS_FORCE_DWORD     = 0x7fffffff
} D3DANTIALIASMODE;

/* DX6/DX7 texture stage filter values (D3DTSS_MAGFILTER, MINFILTER,
 * MIPFILTER). They differ from the DX8+ D3DTEXF_* numbering; which one a
 * DX7 application's states arrive in at the DDI depends on the runtime
 * (docs/ddi/questions-settled.md 12: DX7 contexts send DX7 numbers). */
typedef enum _D3DTEXTUREMAGFILTER {
    D3DTFG_POINT         = 1,
    D3DTFG_LINEAR        = 2,
    D3DTFG_FLATCUBIC     = 3,
    D3DTFG_GAUSSIANCUBIC = 4,
    D3DTFG_ANISOTROPIC   = 5,
    D3DTFG_FORCE_DWORD   = 0x7fffffff
} D3DTEXTUREMAGFILTER;

typedef enum _D3DTEXTUREMINFILTER {
    D3DTFN_POINT       = 1,
    D3DTFN_LINEAR      = 2,
    D3DTFN_ANISOTROPIC = 3,
    D3DTFN_FORCE_DWORD = 0x7fffffff
} D3DTEXTUREMINFILTER;

typedef enum _D3DTEXTUREMIPFILTER {
    D3DTFP_NONE        = 1,
    D3DTFP_POINT       = 2,
    D3DTFP_LINEAR      = 3,
    D3DTFP_FORCE_DWORD = 0x7fffffff
} D3DTEXTUREMIPFILTER;

/* DX7 transform state numbers. DX8+ uses D3DTS_WORLDMATRIX(n) = 256 + n
 * for the world matrices; the others are the same as D3DTS_*. */
#define D3DTRANSFORMSTATE_WORLD             ((D3DTRANSFORMSTATETYPE)1)
#define D3DTRANSFORMSTATE_VIEW              ((D3DTRANSFORMSTATETYPE)2)
#define D3DTRANSFORMSTATE_PROJECTION        ((D3DTRANSFORMSTATETYPE)3)
#define D3DTRANSFORMSTATE_WORLD1            ((D3DTRANSFORMSTATETYPE)4)
#define D3DTRANSFORMSTATE_WORLD2            ((D3DTRANSFORMSTATETYPE)5)
#define D3DTRANSFORMSTATE_WORLD3            ((D3DTRANSFORMSTATETYPE)6)
#define D3DTRANSFORMSTATE_TEXTURE0          ((D3DTRANSFORMSTATETYPE)16)

/* ------------------------------------------------------------------ */
/* DX8 names removed from <d3d9types.h>                                */
/* ------------------------------------------------------------------ */

/* Render states of the DX8 API (and earlier) with no DX9 name. */
#define D3DRS_LINEPATTERN                   ((D3DRENDERSTATETYPE)10)
#define D3DRS_ZVISIBLE                      ((D3DRENDERSTATETYPE)30)
#define D3DRS_EDGEANTIALIAS                 ((D3DRENDERSTATETYPE)40)
#define D3DRS_ZBIAS                         ((D3DRENDERSTATETYPE)47)
#define D3DRS_SOFTWAREVERTEXPROCESSING      ((D3DRENDERSTATETYPE)153)
#define D3DRS_PATCHSEGMENTS                 ((D3DRENDERSTATETYPE)164)
/* DX8 names of DX9's D3DRS_POSITIONDEGREE / D3DRS_NORMALDEGREE. */
#define D3DRS_POSITIONORDER                 ((D3DRENDERSTATETYPE)172)
#define D3DRS_NORMALORDER                   ((D3DRENDERSTATETYPE)173)

/* Sampler states as texture stage states. DX9 moved these to
 * D3DSAMPLERSTATETYPE at the API, but the runtime maps every D3DSAMP_* to
 * these D3DTSS_* numbers and sends sampler state through
 * D3DDP2OP_TEXTURESTAGESTATE. 12..25 are the DX8/DX7 numbers; 29..31
 * exist only at the DDI. How wStage encodes the displacement-map and
 * vertex samplers is not pursued (docs/ddi/questions-settled.md 11). */
#define D3DTSS_ADDRESS                      ((D3DTEXTURESTAGESTATETYPE)12)
#define D3DTSS_ADDRESSU                     ((D3DTEXTURESTAGESTATETYPE)13)
#define D3DTSS_ADDRESSV                     ((D3DTEXTURESTAGESTATETYPE)14)
#define D3DTSS_BORDERCOLOR                  ((D3DTEXTURESTAGESTATETYPE)15)
#define D3DTSS_MAGFILTER                    ((D3DTEXTURESTAGESTATETYPE)16)
#define D3DTSS_MINFILTER                    ((D3DTEXTURESTAGESTATETYPE)17)
#define D3DTSS_MIPFILTER                    ((D3DTEXTURESTAGESTATETYPE)18)
#define D3DTSS_MIPMAPLODBIAS                ((D3DTEXTURESTAGESTATETYPE)19)
#define D3DTSS_MAXMIPLEVEL                  ((D3DTEXTURESTAGESTATETYPE)20)
#define D3DTSS_MAXANISOTROPY                ((D3DTEXTURESTAGESTATETYPE)21)
#define D3DTSS_ADDRESSW                     ((D3DTEXTURESTAGESTATETYPE)25)
#define D3DTSS_SRGBTEXTURE                  ((D3DTEXTURESTAGESTATETYPE)29)
#define D3DTSS_ELEMENTINDEX                 ((D3DTEXTURESTAGESTATETYPE)30)
#define D3DTSS_DMAPOFFSET                   ((D3DTEXTURESTAGESTATETYPE)31)

/* Number of pixel samplers and of vertex samplers the DDI addresses. */
#define D3DHAL_SAMPLER_MAXSAMP              16
#define D3DHAL_SAMPLER_MAXVERTEXSAMP        4

DDI_EXTERN_C_END

#endif /* NV_D3DLEGACY9X_H */
