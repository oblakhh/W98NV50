/*
 * d3dhal9x.h - Direct3D HAL interface (the content of the DDK's d3dhal.h)
 * for a Windows 9x driver serving the DirectX 9.0c runtime: the DX3..DX7
 * HAL callback tables, DrawPrimitives2 with every token through DX9, and
 * the DX8/DX9 GetDriverInfo2 queries.
 *
 * Part of nvlegacy (MIT licence). Independently written; the references
 * for each group are in hal32/ddi/SOURCES.md (every declaration here is
 * matched by at least one of them; `make ddi-check` diffs them all).
 */
#ifndef NV_D3DHAL9X_H
#define NV_D3DHAL9X_H

#include "ddi9x_base.h"
#include "ddrawi9x.h"
#include "d3dlegacy9x.h"

DDI_EXTERN_C_BEGIN

/* ------------------------------------------------------------------ */
/* Device description and global driver data (DDHALINFO.lpD3DGlobal...)*/
/* ------------------------------------------------------------------ */

/* The DX3 device description; DX5+ runtimes build the application-visible
 * D3DDEVICEDESC from this plus GUID_D3DExtendedCaps. */
typedef struct _D3DDeviceDesc_V1 {
    DWORD            dwSize;
    DWORD            dwFlags;               /* D3DDD_* */
    D3DCOLORMODEL    dcmColorModel;         /* D3DCOLOR_RGB */
    DWORD            dwDevCaps;             /* D3DDEVCAPS_* */
    D3DTRANSFORMCAPS dtcTransformCaps;
    BOOL             bClipping;
    D3DLIGHTINGCAPS  dlcLightingCaps;
    D3DPRIMCAPS      dpcLineCaps;
    D3DPRIMCAPS      dpcTriCaps;
    DWORD            dwDeviceRenderBitDepth;    /* DDBD_* */
    DWORD            dwDeviceZBufferBitDepth;   /* DDBD_* */
    DWORD            dwMaxBufferSize;
    DWORD            dwMaxVertexCount;
} D3DDEVICEDESC_V1, *LPD3DDEVICEDESC_V1;

#define D3DDEVICEDESCSIZE_V1 (sizeof(D3DDEVICEDESC_V1))

typedef struct _D3DHAL_GLOBALDRIVERDATA {
    DWORD            dwSize;
    D3DDEVICEDESC_V1 hwCaps;
    DWORD            dwNumVertices;         /* 0 for DP2 drivers */
    DWORD            dwNumClipVertices;
    DWORD            dwNumTextureFormats;
    LPDDSURFACEDESC  lpTextureFormats;      /* DX7-style format list */
} D3DHAL_GLOBALDRIVERDATA, *LPD3DHAL_GLOBALDRIVERDATA;

#define D3DHAL_GLOBALDRIVERDATASIZE (sizeof(D3DHAL_GLOBALDRIVERDATA))

/* Reserve for HEL clipping at the end of the TL vertex buffer. */
#define D3DHAL_NUMCLIPVERTICES      20
#define D3DHAL_DEFAULT_TL_NUM       ((32 * 1024) / sizeof(D3DTLVERTEX))
#define D3DHAL_DEFAULT_H_NUM        ((32 * 1024) / sizeof(D3DHVERTEX))

/* GUID_D3DExtendedCaps reply. The runtime asks with dwExpectedSize equal
 * to the size of the version it knows (V5, V6 or the full DX7 struct). */
typedef struct _D3DHAL_D3DEXTENDEDCAPS {
    DWORD    dwSize;
    /* DirectX 5 */
    DWORD    dwMinTextureWidth, dwMaxTextureWidth;
    DWORD    dwMinTextureHeight, dwMaxTextureHeight;
    DWORD    dwMinStippleWidth, dwMaxStippleWidth;
    DWORD    dwMinStippleHeight, dwMaxStippleHeight;
    /* DirectX 6 */
    DWORD    dwMaxTextureRepeat;
    DWORD    dwMaxTextureAspectRatio;
    DWORD    dwMaxAnisotropy;
    D3DVALUE dvGuardBandLeft;
    D3DVALUE dvGuardBandTop;
    D3DVALUE dvGuardBandRight;
    D3DVALUE dvGuardBandBottom;
    D3DVALUE dvExtentsAdjust;
    DWORD    dwStencilCaps;
    DWORD    dwFVFCaps;         /* low bits: max texture coordinate sets */
    DWORD    dwTextureOpCaps;
    WORD     wMaxTextureBlendStages;
    WORD     wMaxSimultaneousTextures;
    /* DirectX 7 */
    DWORD    dwMaxActiveLights;
    D3DVALUE dvMaxVertexW;
    WORD     wMaxUserClipPlanes;
    WORD     wMaxVertexBlendMatrices;
    DWORD    dwVertexProcessingCaps;
    DWORD    dwReserved1;
    DWORD    dwReserved2;
    DWORD    dwReserved3;
    DWORD    dwReserved4;
} D3DHAL_D3DEXTENDEDCAPS, *LPD3DHAL_D3DEXTENDEDCAPS;

/* Sizes of the DX5 and DX6 versions of the structure above. */
#define D3DHAL_D3DEXTENDEDCAPS_SIZE5 \
    (offsetof(D3DHAL_D3DEXTENDEDCAPS, dwMaxTextureRepeat))
#define D3DHAL_D3DEXTENDEDCAPS_SIZE6 \
    (offsetof(D3DHAL_D3DEXTENDEDCAPS, dwMaxActiveLights))

/* ------------------------------------------------------------------ */
/* DX3 callbacks (DDHALINFO.lpD3DHALCallbacks)                         */
/* ------------------------------------------------------------------ */
typedef struct _D3DHAL_CONTEXTCREATEDATA *LPD3DHAL_CONTEXTCREATEDATA;
typedef struct _D3DHAL_CONTEXTDESTROYDATA *LPD3DHAL_CONTEXTDESTROYDATA;
typedef struct _D3DHAL_CONTEXTDESTROYALLDATA *LPD3DHAL_CONTEXTDESTROYALLDATA;
typedef struct _D3DHAL_SCENECAPTUREDATA *LPD3DHAL_SCENECAPTUREDATA;
typedef struct _D3DHAL_TEXTURECREATEDATA *LPD3DHAL_TEXTURECREATEDATA;
typedef struct _D3DHAL_TEXTUREDESTROYDATA *LPD3DHAL_TEXTUREDESTROYDATA;
typedef struct _D3DHAL_TEXTURESWAPDATA *LPD3DHAL_TEXTURESWAPDATA;
typedef struct _D3DHAL_TEXTUREGETSURFDATA *LPD3DHAL_TEXTUREGETSURFDATA;

typedef DWORD (DDI_CB *LPD3DHAL_CONTEXTCREATECB)(LPD3DHAL_CONTEXTCREATEDATA);
typedef DWORD (DDI_CB *LPD3DHAL_CONTEXTDESTROYCB)(LPD3DHAL_CONTEXTDESTROYDATA);
typedef DWORD (DDI_CB *LPD3DHAL_CONTEXTDESTROYALLCB)(LPD3DHAL_CONTEXTDESTROYALLDATA);
typedef DWORD (DDI_CB *LPD3DHAL_SCENECAPTURECB)(LPD3DHAL_SCENECAPTUREDATA);
typedef DWORD (DDI_CB *LPD3DHAL_TEXTURECREATECB)(LPD3DHAL_TEXTURECREATEDATA);
typedef DWORD (DDI_CB *LPD3DHAL_TEXTUREDESTROYCB)(LPD3DHAL_TEXTUREDESTROYDATA);
typedef DWORD (DDI_CB *LPD3DHAL_TEXTURESWAPCB)(LPD3DHAL_TEXTURESWAPDATA);
typedef DWORD (DDI_CB *LPD3DHAL_TEXTUREGETSURFCB)(LPD3DHAL_TEXTUREGETSURFDATA);

/*
 * The DX3 table. The execute-buffer era slots (Execute, ExecuteClipped,
 * RenderState, RenderPrimitive, the matrix, viewport, light and material
 * calls, GetState) are only used by drivers without DrawPrimitives2; they
 * are typed LPVOID here and must be NULL.
 */
typedef struct _D3DHAL_CALLBACKS {
    DWORD                        dwSize;
    LPD3DHAL_CONTEXTCREATECB     ContextCreate;
    LPD3DHAL_CONTEXTDESTROYCB    ContextDestroy;
    LPD3DHAL_CONTEXTDESTROYALLCB ContextDestroyAll;
    LPD3DHAL_SCENECAPTURECB      SceneCapture;
    LPVOID                       Execute;
    LPVOID                       ExecuteClipped;
    LPVOID                       RenderState;
    LPVOID                       RenderPrimitive;
    DWORD                        dwReserved;
    LPD3DHAL_TEXTURECREATECB     TextureCreate;
    LPD3DHAL_TEXTUREDESTROYCB    TextureDestroy;
    LPD3DHAL_TEXTURESWAPCB       TextureSwap;
    LPD3DHAL_TEXTUREGETSURFCB    TextureGetSurf;
    LPVOID                       MatrixCreate;
    LPVOID                       MatrixDestroy;
    LPVOID                       MatrixSetData;
    LPVOID                       MatrixGetData;
    LPVOID                       SetViewportData;
    LPVOID                       LightSet;
    LPVOID                       MaterialCreate;
    LPVOID                       MaterialDestroy;
    LPVOID                       MaterialSetData;
    LPVOID                       MaterialGetData;
    LPVOID                       GetState;
    DWORD                        dwReserved0;
    DWORD                        dwReserved1;
    DWORD                        dwReserved2;
    DWORD                        dwReserved3;
    DWORD                        dwReserved4;
    DWORD                        dwReserved5;
    DWORD                        dwReserved6;
    DWORD                        dwReserved7;
    DWORD                        dwReserved8;
    DWORD                        dwReserved9;
} D3DHAL_CALLBACKS, *LPD3DHAL_CALLBACKS;

#define D3DHAL_SIZE_V1 sizeof(D3DHAL_CALLBACKS)

typedef struct _D3DHAL_CONTEXTCREATEDATA {
    DDI_ANON union {
        LPDDRAWI_DIRECTDRAW_GBL lpDDGbl;    /* before DX7 */
        LPDDRAWI_DIRECTDRAW_LCL lpDDLcl;    /* DX7+ */
    };
    DDI_ANON union {
        LPDIRECTDRAWSURFACE       lpDDS;
        LPDDRAWI_DDRAWSURFACE_LCL lpDDSLcl; /* DX7+: render target */
    };
    DDI_ANON union {
        LPDIRECTDRAWSURFACE       lpDDSZ;
        LPDDRAWI_DDRAWSURFACE_LCL lpDDSZLcl;    /* DX7+: depth buffer */
    };
    DDI_ANON union {
        DWORD     dwPID;
        ULONG_PTR dwrstates;    /* out: driver's render state array */
    };
    ULONG_PTR dwhContext;       /* out */
    HRESULT   ddrval;
} D3DHAL_CONTEXTCREATEDATA;

typedef struct _D3DHAL_CONTEXTDESTROYDATA {
    ULONG_PTR dwhContext;
    HRESULT   ddrval;
} D3DHAL_CONTEXTDESTROYDATA;

typedef struct _D3DHAL_CONTEXTDESTROYALLDATA {
    DWORD   dwPID;
    HRESULT ddrval;
} D3DHAL_CONTEXTDESTROYALLDATA;

typedef struct _D3DHAL_SCENECAPTUREDATA {
    ULONG_PTR dwhContext;
    DWORD     dwFlag;           /* D3DHAL_SCENE_CAPTURE_* */
    HRESULT   ddrval;
} D3DHAL_SCENECAPTUREDATA;

#define D3DHAL_SCENE_CAPTURE_START  0x00000000L
#define D3DHAL_SCENE_CAPTURE_END    0x00000001L

/* DX5..DX6 texture handles (IDirect3DTexture2::GetHandle). */
typedef struct _D3DHAL_TEXTURECREATEDATA {
    ULONG_PTR           dwhContext;
    LPDIRECTDRAWSURFACE lpDDS;
    DWORD               dwHandle;   /* out */
    HRESULT             ddrval;
} D3DHAL_TEXTURECREATEDATA;

typedef struct _D3DHAL_TEXTUREDESTROYDATA {
    ULONG_PTR dwhContext;
    DWORD     dwHandle;
    HRESULT   ddrval;
} D3DHAL_TEXTUREDESTROYDATA;

typedef struct _D3DHAL_TEXTURESWAPDATA {
    ULONG_PTR dwhContext;
    DWORD     dwHandle1;
    DWORD     dwHandle2;
    HRESULT   ddrval;
} D3DHAL_TEXTURESWAPDATA;

typedef struct _D3DHAL_TEXTUREGETSURFDATA {
    ULONG_PTR dwhContext;
    ULONG_PTR lpDDS;            /* out */
    DWORD     dwHandle;
    HRESULT   ddrval;
} D3DHAL_TEXTUREGETSURFDATA;

/* Return codes of the DX3 callbacks (in ddrval). */
#define D3DHAL_CONTEXT_BAD          0x000000200L
#define D3DHAL_OUTOFCONTEXTS        0x000000201L
#define D3DHAL_EXECUTE_ABORT        0x00000210L
#define D3DHAL_EXECUTE_UNHANDLED    0x00000211L

/* ------------------------------------------------------------------ */
/* DX5 callbacks (GUID_D3DCallbacks2)                                   */
/* ------------------------------------------------------------------ */
typedef struct _D3DHAL_SETRENDERTARGETDATA *LPD3DHAL_SETRENDERTARGETDATA;
typedef struct _D3DHAL_CLEARDATA *LPD3DHAL_CLEARDATA;
typedef struct _D3DHAL_DRAWONEPRIMITIVEDATA *LPD3DHAL_DRAWONEPRIMITIVEDATA;
typedef struct _D3DHAL_DRAWONEINDEXEDPRIMITIVEDATA *LPD3DHAL_DRAWONEINDEXEDPRIMITIVEDATA;
typedef struct _D3DHAL_DRAWPRIMITIVESDATA *LPD3DHAL_DRAWPRIMITIVESDATA;

typedef DWORD (DDI_CB *LPD3DHAL_SETRENDERTARGETCB)(LPD3DHAL_SETRENDERTARGETDATA);
typedef DWORD (DDI_CB *LPD3DHAL_CLEARCB)(LPD3DHAL_CLEARDATA);
typedef DWORD (DDI_CB *LPD3DHAL_DRAWONEPRIMITIVECB)(LPD3DHAL_DRAWONEPRIMITIVEDATA);
typedef DWORD (DDI_CB *LPD3DHAL_DRAWONEINDEXEDPRIMITIVECB)(LPD3DHAL_DRAWONEINDEXEDPRIMITIVEDATA);
typedef DWORD (DDI_CB *LPD3DHAL_DRAWPRIMITIVESCB)(LPD3DHAL_DRAWPRIMITIVESDATA);

typedef struct _D3DHAL_CALLBACKS2 {
    DWORD                              dwSize;
    DWORD                              dwFlags; /* D3DHAL2_CB32_* */
    LPD3DHAL_SETRENDERTARGETCB         SetRenderTarget;
    LPD3DHAL_CLEARCB                   Clear;
    LPD3DHAL_DRAWONEPRIMITIVECB        DrawOnePrimitive;
    LPD3DHAL_DRAWONEINDEXEDPRIMITIVECB DrawOneIndexedPrimitive;
    LPD3DHAL_DRAWPRIMITIVESCB          DrawPrimitives;
} D3DHAL_CALLBACKS2, *LPD3DHAL_CALLBACKS2;

#define D3DHAL_CALLBACKS2SIZE sizeof(D3DHAL_CALLBACKS2)

#define D3DHAL2_CB32_SETRENDERTARGET            0x00000001L
#define D3DHAL2_CB32_CLEAR                      0x00000002L
#define D3DHAL2_CB32_DRAWONEPRIMITIVE           0x00000004L
#define D3DHAL2_CB32_DRAWONEINDEXEDPRIMITIVE    0x00000008L
#define D3DHAL2_CB32_DRAWPRIMITIVES             0x00000010L

typedef struct _D3DHAL_SETRENDERTARGETDATA {
    ULONG_PTR dwhContext;
    DDI_ANON union {
        LPDIRECTDRAWSURFACE       lpDDS;
        LPDDRAWI_DDRAWSURFACE_LCL lpDDSLcl;
    };
    DDI_ANON union {
        LPDIRECTDRAWSURFACE       lpDDSZ;
        LPDDRAWI_DDRAWSURFACE_LCL lpDDSZLcl;
    };
    HRESULT ddrval;
} D3DHAL_SETRENDERTARGETDATA;

typedef struct _D3DHAL_CLEARDATA {
    ULONG_PTR dwhContext;
    DWORD     dwFlags;          /* D3DCLEAR_TARGET / D3DCLEAR_ZBUFFER */
    DWORD     dwFillColor;
    DWORD     dwFillDepth;
    LPD3DRECT lpRects;
    DWORD     dwNumRects;
    HRESULT   ddrval;
} D3DHAL_CLEARDATA;

typedef struct _D3DHAL_DRAWONEPRIMITIVEDATA {
    ULONG_PTR        dwhContext;
    DWORD            dwFlags;
    D3DPRIMITIVETYPE PrimitiveType;
    DDI_ANON union {
        D3DVERTEXTYPE VertexType;   /* DX3..DX5 */
        DWORD         dwFVFControl; /* DX6+: FVF code */
    };
    LPVOID           lpvVertices;
    DWORD            dwNumVertices;
    DWORD            dwReserved;
    HRESULT          ddrval;
} D3DHAL_DRAWONEPRIMITIVEDATA;

typedef struct _D3DHAL_DRAWONEINDEXEDPRIMITIVEDATA {
    ULONG_PTR        dwhContext;
    DWORD            dwFlags;
    D3DPRIMITIVETYPE PrimitiveType;
    DDI_ANON union {
        D3DVERTEXTYPE VertexType;   /* DX3..DX5 */
        DWORD         dwFVFControl; /* DX6+: FVF code */
    };
    LPVOID           lpvVertices;
    DWORD            dwNumVertices;
    LPWORD           lpwIndices;
    DWORD            dwNumIndices;
    HRESULT          ddrval;
} D3DHAL_DRAWONEINDEXEDPRIMITIVEDATA;

typedef struct _D3DHAL_DRAWPRIMCOUNTS {
    WORD wNumStateChanges;
    WORD wPrimitiveType;
    WORD wVertexType;
    WORD wNumVertices;
} D3DHAL_DRAWPRIMCOUNTS, *LPD3DHAL_DRAWPRIMCOUNTS;

typedef struct _D3DHAL_DRAWPRIMITIVESDATA {
    ULONG_PTR dwhContext;
    DWORD     dwFlags;
    LPVOID    lpvData;          /* PRIMCOUNTS, state pairs, vertices */
    DWORD     dwFVFControl;     /* FVF code (older DDKs: dwReserved) */
    HRESULT   ddrval;
} D3DHAL_DRAWPRIMITIVESDATA;

/* ------------------------------------------------------------------ */
/* DX6/DX7 callbacks (GUID_D3DCallbacks3)                              */
/* ------------------------------------------------------------------ */
typedef struct _D3DHAL_CLEAR2DATA *LPD3DHAL_CLEAR2DATA;
typedef struct _D3DHAL_VALIDATETEXTURESTAGESTATEDATA *LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA;
typedef struct _D3DHAL_DRAWPRIMITIVES2DATA *LPD3DHAL_DRAWPRIMITIVES2DATA;

typedef DWORD (DDI_CB *LPD3DHAL_CLEAR2CB)(LPD3DHAL_CLEAR2DATA);
typedef DWORD (DDI_CB *LPD3DHAL_VALIDATETEXTURESTAGESTATECB)(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA);
typedef DWORD (DDI_CB *LPD3DHAL_DRAWPRIMITIVES2CB)(LPD3DHAL_DRAWPRIMITIVES2DATA);

typedef struct _D3DHAL_CALLBACKS3 {
    DWORD                                dwSize;
    DWORD                                dwFlags;   /* D3DHAL3_CB32_* */
    LPD3DHAL_CLEAR2CB                    Clear2;
    LPVOID                               lpvReserved;
    LPD3DHAL_VALIDATETEXTURESTAGESTATECB ValidateTextureStageState;
    LPD3DHAL_DRAWPRIMITIVES2CB           DrawPrimitives2;
} D3DHAL_CALLBACKS3, *LPD3DHAL_CALLBACKS3;

#define D3DHAL_CALLBACKS3SIZE sizeof(D3DHAL_CALLBACKS3)

#define D3DHAL3_CB32_CLEAR2                     0x00000001L
#define D3DHAL3_CB32_RESERVED                   0x00000002L
#define D3DHAL3_CB32_VALIDATETEXTURESTAGESTATE  0x00000004L
#define D3DHAL3_CB32_DRAWPRIMITIVES2            0x00000008L

typedef struct _D3DHAL_CLEAR2DATA {
    ULONG_PTR dwhContext;
    DWORD     dwFlags;          /* D3DCLEAR_TARGET | ZBUFFER | STENCIL */
    DWORD     dwFillColor;
    D3DVALUE  dvFillDepth;
    DWORD     dwFillStencil;
    LPD3DRECT lpRects;
    DWORD     dwNumRects;
    HRESULT   ddrval;
} D3DHAL_CLEAR2DATA;

typedef struct _D3DHAL_VALIDATETEXTURESTAGESTATEDATA {
    ULONG_PTR dwhContext;
    DWORD     dwFlags;          /* 0 */
    ULONG_PTR dwReserved;
    DWORD     dwNumPasses;      /* out */
    HRESULT   ddrval;
} D3DHAL_VALIDATETEXTURESTAGESTATEDATA;

typedef struct _D3DHAL_DRAWPRIMITIVES2DATA {
    ULONG_PTR                 dwhContext;
    DWORD                     dwFlags;          /* D3DHALDP2_* in/out */
    DWORD                     dwVertexType;     /* FVF of the vertices */
    LPDDRAWI_DDRAWSURFACE_LCL lpDDCommands;
    DWORD                     dwCommandOffset;
    DWORD                     dwCommandLength;
    DDI_ANON union {
        LPDDRAWI_DDRAWSURFACE_LCL lpDDVertex;
        LPVOID                    lpVertices;   /* D3DHALDP2_USERMEMVERTICES */
    };
    DWORD                     dwVertexOffset;
    DWORD                     dwVertexLength;
    DWORD                     dwReqVertexBufSize;
    DWORD                     dwReqCommandBufSize;
    LPDWORD                   lpdwRStates;      /* runtime's render state array */
    DDI_ANON union {
        DWORD   dwVertexSize;   /* in */
        HRESULT ddrval;         /* out */
    };
    DWORD                     dwErrorOffset;    /* out: first unhandled byte */
} D3DHAL_DRAWPRIMITIVES2DATA;

#define D3DHALDP2_USERMEMVERTICES   0x00000001L
#define D3DHALDP2_EXECUTEBUFFER     0x00000002L
#define D3DHALDP2_SWAPVERTEXBUFFER  0x00000004L
#define D3DHALDP2_SWAPCOMMANDBUFFER 0x00000008L
#define D3DHALDP2_REQVERTEXBUFSIZE  0x00000010L
#define D3DHALDP2_REQCOMMANDBUFSIZE 0x00000020L
#define D3DHALDP2_VIDMEMVERTEXBUF   0x00000040L
#define D3DHALDP2_VIDMEMCOMMANDBUF  0x00000080L

/* Returned in ddrval to make the runtime parse a token the driver does not
 * know, through the callback from GUID_D3DParseUnknownCommandCallback. */
#define D3DERR_COMMAND_UNPARSED     MAKE_DDHRESULT(3000)

typedef HRESULT (DDI_CB *PFND3DPARSEUNKNOWNCOMMAND)(LPVOID lpvCommands,
                                                    LPVOID *lplpvReturnedCommand);

/* ------------------------------------------------------------------ */
/* DrawPrimitives2 command stream                                      */
/* ------------------------------------------------------------------ */
typedef struct _D3DHAL_DP2COMMAND {
    BYTE bCommand;              /* D3DDP2OP_* */
    BYTE bReserved;
    DDI_ANON union {
        WORD wPrimitiveCount;
        WORD wStateCount;
    };
} D3DHAL_DP2COMMAND, *LPD3DHAL_DP2COMMAND;

typedef enum _D3DHAL_DP2OPERATION {
    D3DDP2OP_POINTS                 = 1,
    D3DDP2OP_INDEXEDLINELIST        = 2,
    D3DDP2OP_INDEXEDTRIANGLELIST    = 3,
    D3DDP2OP_RESERVED0              = 4,    /* runtime front end only */
    D3DDP2OP_RENDERSTATE            = 8,
    D3DDP2OP_LINELIST               = 15,
    D3DDP2OP_LINESTRIP              = 16,
    D3DDP2OP_INDEXEDLINESTRIP       = 17,
    D3DDP2OP_TRIANGLELIST           = 18,
    D3DDP2OP_TRIANGLESTRIP          = 19,
    D3DDP2OP_INDEXEDTRIANGLESTRIP   = 20,
    D3DDP2OP_TRIANGLEFAN            = 21,
    D3DDP2OP_INDEXEDTRIANGLEFAN     = 22,
    D3DDP2OP_TRIANGLEFAN_IMM        = 23,
    D3DDP2OP_LINELIST_IMM           = 24,
    D3DDP2OP_TEXTURESTAGESTATE      = 25,
    D3DDP2OP_INDEXEDTRIANGLELIST2   = 26,
    D3DDP2OP_INDEXEDLINELIST2       = 27,
    D3DDP2OP_VIEWPORTINFO           = 28,
    D3DDP2OP_WINFO                  = 29,
    /* DX6 */
    D3DDP2OP_SETPALETTE             = 30,
    D3DDP2OP_UPDATEPALETTE          = 31,
    /* DX7 */
    D3DDP2OP_ZRANGE                 = 32,
    D3DDP2OP_SETMATERIAL            = 33,
    D3DDP2OP_SETLIGHT               = 34,
    D3DDP2OP_CREATELIGHT            = 35,
    D3DDP2OP_SETTRANSFORM           = 36,
    D3DDP2OP_EXT                    = 37,
    D3DDP2OP_TEXBLT                 = 38,
    D3DDP2OP_STATESET               = 39,
    D3DDP2OP_SETPRIORITY            = 40,
    D3DDP2OP_SETRENDERTARGET        = 41,
    D3DDP2OP_CLEAR                  = 42,
    D3DDP2OP_SETTEXLOD              = 43,
    D3DDP2OP_SETCLIPPLANE           = 44,
    /* DX8 */
    D3DDP2OP_CREATEVERTEXSHADER     = 45,
    D3DDP2OP_DELETEVERTEXSHADER     = 46,
    D3DDP2OP_SETVERTEXSHADER        = 47,
    D3DDP2OP_SETVERTEXSHADERCONST   = 48,
    D3DDP2OP_SETSTREAMSOURCE        = 49,
    D3DDP2OP_SETSTREAMSOURCEUM      = 50,
    D3DDP2OP_SETINDICES             = 51,
    D3DDP2OP_DRAWPRIMITIVE          = 52,
    D3DDP2OP_DRAWINDEXEDPRIMITIVE   = 53,
    D3DDP2OP_CREATEPIXELSHADER      = 54,
    D3DDP2OP_DELETEPIXELSHADER      = 55,
    D3DDP2OP_SETPIXELSHADER         = 56,
    D3DDP2OP_SETPIXELSHADERCONST    = 57,
    D3DDP2OP_CLIPPEDTRIANGLEFAN     = 58,
    D3DDP2OP_DRAWPRIMITIVE2         = 59,
    D3DDP2OP_DRAWINDEXEDPRIMITIVE2  = 60,
    D3DDP2OP_DRAWRECTPATCH          = 61,
    D3DDP2OP_DRAWTRIPATCH           = 62,
    D3DDP2OP_VOLUMEBLT              = 63,
    D3DDP2OP_BUFFERBLT              = 64,
    D3DDP2OP_MULTIPLYTRANSFORM      = 65,
    D3DDP2OP_ADDDIRTYRECT           = 66,
    D3DDP2OP_ADDDIRTYBOX            = 67,
    /* DX9 */
    D3DDP2OP_CREATEVERTEXSHADERDECL = 71,
    D3DDP2OP_DELETEVERTEXSHADERDECL = 72,
    D3DDP2OP_SETVERTEXSHADERDECL    = 73,
    D3DDP2OP_CREATEVERTEXSHADERFUNC = 74,
    D3DDP2OP_DELETEVERTEXSHADERFUNC = 75,
    D3DDP2OP_SETVERTEXSHADERFUNC    = 76,
    D3DDP2OP_SETVERTEXSHADERCONSTI  = 77,
    D3DDP2OP_SETSCISSORRECT         = 79,
    D3DDP2OP_SETSTREAMSOURCE2       = 80,
    D3DDP2OP_BLT                    = 81,
    D3DDP2OP_COLORFILL              = 82,
    D3DDP2OP_SETVERTEXSHADERCONSTB  = 83,
    D3DDP2OP_CREATEQUERY            = 84,
    D3DDP2OP_SETRENDERTARGET2       = 85,
    D3DDP2OP_SETDEPTHSTENCIL        = 86,
    D3DDP2OP_RESPONSECONTINUE       = 87,
    D3DDP2OP_RESPONSEQUERY          = 88,
    D3DDP2OP_GENERATEMIPSUBLEVELS   = 89,
    D3DDP2OP_DELETEQUERY            = 90,
    D3DDP2OP_ISSUEQUERY             = 91,
    D3DDP2OP_SETPIXELSHADERCONSTI   = 93,
    D3DDP2OP_SETPIXELSHADERCONSTB   = 94,
    D3DDP2OP_SETSTREAMSOURCEFREQ    = 95,
    D3DDP2OP_SURFACEBLT             = 96
} D3DHAL_DP2OPERATION;

/* --- primitives (DX6) --- */
typedef struct _D3DHAL_DP2POINTS {
    WORD wCount;
    WORD wVStart;
} D3DHAL_DP2POINTS, *LPD3DHAL_DP2POINTS;

typedef struct _D3DHAL_DP2STARTVERTEX {
    WORD wVStart;
} D3DHAL_DP2STARTVERTEX, *LPD3DHAL_DP2STARTVERTEX;

typedef struct _D3DHAL_DP2LINELIST {
    WORD wVStart;
} D3DHAL_DP2LINELIST, *LPD3DHAL_DP2LINELIST;

typedef struct _D3DHAL_DP2INDEXEDLINELIST {
    WORD wV1;
    WORD wV2;
} D3DHAL_DP2INDEXEDLINELIST, *LPD3DHAL_DP2INDEXEDLINELIST;

typedef struct _D3DHAL_DP2LINESTRIP {
    WORD wVStart;
} D3DHAL_DP2LINESTRIP, *LPD3DHAL_DP2LINESTRIP;

typedef struct _D3DHAL_DP2INDEXEDLINESTRIP {
    WORD wV[2];
} D3DHAL_DP2INDEXEDLINESTRIP, *LPD3DHAL_DP2INDEXEDLINESTRIP;

typedef struct _D3DHAL_DP2TRIANGLELIST {
    WORD wVStart;
} D3DHAL_DP2TRIANGLELIST, *LPD3DHAL_DP2TRIANGLELIST;

typedef struct _D3DHAL_DP2INDEXEDTRIANGLELIST {
    WORD wV1;
    WORD wV2;
    WORD wV3;
    WORD wFlags;                /* D3DTRIFLAG_* edge flags */
} D3DHAL_DP2INDEXEDTRIANGLELIST, *LPD3DHAL_DP2INDEXEDTRIANGLELIST;

typedef struct _D3DHAL_DP2INDEXEDTRIANGLELIST2 {
    WORD wV1;
    WORD wV2;
    WORD wV3;
} D3DHAL_DP2INDEXEDTRIANGLELIST2, *LPD3DHAL_DP2INDEXEDTRIANGLELIST2;

typedef struct _D3DHAL_DP2TRIANGLESTRIP {
    WORD wVStart;
} D3DHAL_DP2TRIANGLESTRIP, *LPD3DHAL_DP2TRIANGLESTRIP;

typedef struct _D3DHAL_DP2INDEXEDTRIANGLESTRIP {
    WORD wV[3];
} D3DHAL_DP2INDEXEDTRIANGLESTRIP, *LPD3DHAL_DP2INDEXEDTRIANGLESTRIP;

typedef struct _D3DHAL_DP2TRIANGLEFAN {
    WORD wVStart;
} D3DHAL_DP2TRIANGLEFAN, *LPD3DHAL_DP2TRIANGLEFAN;

typedef struct _D3DHAL_DP2INDEXEDTRIANGLEFAN {
    WORD wV[3];
} D3DHAL_DP2INDEXEDTRIANGLEFAN, *LPD3DHAL_DP2INDEXEDTRIANGLEFAN;

typedef struct _D3DHAL_DP2TRIANGLEFAN_IMM {
    DWORD dwEdgeFlags;
} D3DHAL_DP2TRIANGLEFAN_IMM, *LPD3DHAL_DP2TRIANGLEFAN_IMM;

/* --- state --- */
typedef struct _D3DHAL_DP2RENDERSTATE {
    D3DRENDERSTATETYPE RenderState;
    DDI_ANON union {
        D3DVALUE dvState;
        DWORD    dwState;
    };
} D3DHAL_DP2RENDERSTATE, *LPD3DHAL_DP2RENDERSTATE;

typedef struct _D3DHAL_DP2TEXTURESTAGESTATE {
    WORD  wStage;
    WORD  TSState;              /* D3DTSS_* (sampler states in DX8 numbering) */
    DWORD dwValue;
} D3DHAL_DP2TEXTURESTAGESTATE, *LPD3DHAL_DP2TEXTURESTAGESTATE;

/* TSState 0 carries the texture (surface) handle of the stage. */
#define D3DTSS_TEXTUREMAP 0

/* Render state numbers that only exist at the DDI. */
#define D3DRENDERSTATE_EVICTMANAGEDTEXTURES ((D3DRENDERSTATETYPE)61)
#define D3DRENDERSTATE_SCENECAPTURE         ((D3DRENDERSTATETYPE)62)
#define D3DRS_DELETERTPATCH                 ((D3DRENDERSTATETYPE)169)
#define D3DRS_MAXVERTEXSHADERINST           ((D3DRENDERSTATETYPE)196)
#define D3DRS_MAXPIXELSHADERINST            ((D3DRENDERSTATETYPE)197)
/* Default (and "no limit") value of the two MAX*SHADERINST states. */
#define D3DINFINITEINSTRUCTIONS             0xffffffffUL

typedef struct _D3DHAL_DP2VIEWPORTINFO {
    DWORD dwX;
    DWORD dwY;
    DWORD dwWidth;
    DWORD dwHeight;
} D3DHAL_DP2VIEWPORTINFO, *LPD3DHAL_DP2VIEWPORTINFO;

typedef struct _D3DHAL_DP2WINFO {
    D3DVALUE dvWNear;
    D3DVALUE dvWFar;
} D3DHAL_DP2WINFO, *LPD3DHAL_DP2WINFO;

typedef struct _D3DHAL_DP2SETPALETTE {
    DWORD dwPaletteHandle;
    DWORD dwPaletteFlags;       /* DDRAWIPAL_* */
    DWORD dwSurfaceHandle;
} D3DHAL_DP2SETPALETTE, *LPD3DHAL_DP2SETPALETTE;

/* Followed by wNumEntries PALETTEENTRY values. */
typedef struct _D3DHAL_DP2UPDATEPALETTE {
    DWORD dwPaletteHandle;
    WORD  wStartIndex;
    WORD  wNumEntries;
} D3DHAL_DP2UPDATEPALETTE, *LPD3DHAL_DP2UPDATEPALETTE;

typedef struct _D3DHAL_DP2ZRANGE {
    D3DVALUE dvMinZ;
    D3DVALUE dvMaxZ;
} D3DHAL_DP2ZRANGE, *LPD3DHAL_DP2ZRANGE;

typedef D3DMATERIAL7 D3DHAL_DP2SETMATERIAL, *LPD3DHAL_DP2SETMATERIAL;

/* Followed by a D3DLIGHT7 when dwDataType is D3DHAL_SETLIGHT_DATA. */
typedef struct _D3DHAL_DP2SETLIGHT {
    DWORD dwIndex;
    DWORD dwDataType;           /* D3DHAL_SETLIGHT_* */
} D3DHAL_DP2SETLIGHT, *LPD3DHAL_DP2SETLIGHT;

#define D3DHAL_SETLIGHT_ENABLE      0
#define D3DHAL_SETLIGHT_DISABLE     1
#define D3DHAL_SETLIGHT_DATA        2

typedef struct _D3DHAL_DP2CREATELIGHT {
    DWORD dwIndex;
} D3DHAL_DP2CREATELIGHT, *LPD3DHAL_DP2CREATELIGHT;

typedef struct _D3DHAL_DP2SETTRANSFORM {
    D3DTRANSFORMSTATETYPE xfrmType;
    D3DMATRIX             matrix;
} D3DHAL_DP2SETTRANSFORM, *LPD3DHAL_DP2SETTRANSFORM;

typedef struct _D3DHAL_DP2EXT {
    DWORD dwExtToken;
    DWORD dwSize;
} D3DHAL_DP2EXT, *LPD3DHAL_DP2EXT;

typedef struct _D3DHAL_DP2TEXBLT {
    DWORD dwDDDestSurface;      /* surface handle, 0 = preload only */
    DWORD dwDDSrcSurface;
    POINT pDest;
    RECTL rSrc;
    DWORD dwFlags;
} D3DHAL_DP2TEXBLT, *LPD3DHAL_DP2TEXBLT;

typedef struct _D3DHAL_DP2STATESET {
    DWORD             dwOperation;  /* D3DHAL_STATESET* */
    DWORD             dwParam;      /* state block handle */
    D3DSTATEBLOCKTYPE sbType;
} D3DHAL_DP2STATESET, *LPD3DHAL_DP2STATESET;

#define D3DHAL_STATESETBEGIN        0
#define D3DHAL_STATESETEND          1
#define D3DHAL_STATESETDELETE       2
#define D3DHAL_STATESETEXECUTE      3
#define D3DHAL_STATESETCAPTURE      4
#define D3DHAL_STATESETCREATE       5   /* DX8 */

typedef struct _D3DHAL_DP2SETPRIORITY {
    DWORD dwDDSurface;
    DWORD dwPriority;
} D3DHAL_DP2SETPRIORITY, *LPD3DHAL_DP2SETPRIORITY;

typedef struct _D3DHAL_DP2SETRENDERTARGET {
    DWORD hRenderTarget;
    DWORD hZBuffer;
} D3DHAL_DP2SETRENDERTARGET, *LPD3DHAL_DP2SETRENDERTARGET;

/* wStateCount (in the command) gives the number of rectangles. */
typedef struct _D3DHAL_DP2CLEAR {
    DWORD    dwFlags;           /* D3DCLEAR_* */
    DWORD    dwFillColor;
    D3DVALUE dvFillDepth;
    DWORD    dwFillStencil;
    RECT     Rects[1];
} D3DHAL_DP2CLEAR, *LPD3DHAL_DP2CLEAR;

typedef struct _D3DHAL_DP2SETTEXLOD {
    DWORD dwDDSurface;
    DWORD dwLOD;
} D3DHAL_DP2SETTEXLOD, *LPD3DHAL_DP2SETTEXLOD;

typedef struct _D3DHAL_DP2SETCLIPPLANE {
    DWORD    dwIndex;
    D3DVALUE plane[4];
} D3DHAL_DP2SETCLIPPLANE, *LPD3DHAL_DP2SETCLIPPLANE;

/* --- DX8 --- */

/* Followed by dwDeclSize bytes of D3DVSD_* declaration tokens, then
 * dwCodeSize bytes of shader tokens (0 for a fixed-function shader). */
typedef struct _D3DHAL_DP2CREATEVERTEXSHADER {
    DWORD dwHandle;
    DWORD dwDeclSize;
    DWORD dwCodeSize;
} D3DHAL_DP2CREATEVERTEXSHADER, *LPD3DHAL_DP2CREATEVERTEXSHADER;

/* DELETE/SET VERTEXSHADER; in DX9 also the DELETE/SET of DECL and FUNC.
 * For DX8 SETVERTEXSHADER a handle with bit 0 clear is an FVF code; for
 * DX9 SETVERTEXSHADERDECL bit 0 set marks a declaration handle, clear an
 * FVF code. */
typedef struct _D3DHAL_DP2VERTEXSHADER {
    DWORD dwHandle;
} D3DHAL_DP2VERTEXSHADER, *LPD3DHAL_DP2VERTEXSHADER;

/* Followed by dwCount 4-float registers (I: 4-int, B: one BOOL each). */
typedef struct _D3DHAL_DP2SETVERTEXSHADERCONST {
    DWORD dwRegister;
    DWORD dwCount;
} D3DHAL_DP2SETVERTEXSHADERCONST, *LPD3DHAL_DP2SETVERTEXSHADERCONST;

typedef struct _D3DHAL_DP2SETSTREAMSOURCE {
    DWORD dwStream;
    DWORD dwVBHandle;
    DWORD dwStride;
} D3DHAL_DP2SETSTREAMSOURCE, *LPD3DHAL_DP2SETSTREAMSOURCE;

/* Vertices come from lpVertices of the DP2 call (user memory). */
typedef struct _D3DHAL_DP2SETSTREAMSOURCEUM {
    DWORD dwStream;
    DWORD dwStride;
} D3DHAL_DP2SETSTREAMSOURCEUM, *LPD3DHAL_DP2SETSTREAMSOURCEUM;

typedef struct _D3DHAL_DP2SETINDICES {
    DWORD dwVBHandle;
    DWORD dwStride;             /* 2 or 4 */
} D3DHAL_DP2SETINDICES, *LPD3DHAL_DP2SETINDICES;

typedef struct _D3DHAL_DP2DRAWPRIMITIVE {
    D3DPRIMITIVETYPE primType;
    DWORD            VStart;
    DWORD            PrimitiveCount;
} D3DHAL_DP2DRAWPRIMITIVE, *LPD3DHAL_DP2DRAWPRIMITIVE;

typedef struct _D3DHAL_DP2DRAWINDEXEDPRIMITIVE {
    D3DPRIMITIVETYPE primType;
    INT              BaseVertexIndex;
    DWORD            MinIndex;
    DWORD            NumVertices;
    DWORD            StartIndex;
    DWORD            PrimitiveCount;
} D3DHAL_DP2DRAWINDEXEDPRIMITIVE, *LPD3DHAL_DP2DRAWINDEXEDPRIMITIVE;

/* Followed by dwCodeSize bytes of pixel shader tokens. */
typedef struct _D3DHAL_DP2CREATEPIXELSHADER {
    DWORD dwHandle;
    DWORD dwCodeSize;
} D3DHAL_DP2CREATEPIXELSHADER, *LPD3DHAL_DP2CREATEPIXELSHADER;

typedef struct _D3DHAL_DP2PIXELSHADER {
    DWORD dwHandle;
} D3DHAL_DP2PIXELSHADER, *LPD3DHAL_DP2PIXELSHADER;

typedef struct _D3DHAL_DP2SETPIXELSHADERCONST {
    DWORD dwRegister;
    DWORD dwCount;
} D3DHAL_DP2SETPIXELSHADERCONST, *LPD3DHAL_DP2SETPIXELSHADERCONST;

typedef struct _D3DHAL_CLIPPEDTRIANGLEFAN {
    DWORD FirstVertexOffset;    /* bytes into the vertex buffer */
    DWORD dwEdgeFlags;
    DWORD PrimitiveCount;
} D3DHAL_CLIPPEDTRIANGLEFAN, *LPD3DHAL_CLIPPEDTRIANGLEFAN;

typedef struct _D3DHAL_DP2DRAWPRIMITIVE2 {
    D3DPRIMITIVETYPE primType;
    DWORD            FirstVertexOffset;     /* bytes */
    DWORD            PrimitiveCount;
} D3DHAL_DP2DRAWPRIMITIVE2, *LPD3DHAL_DP2DRAWPRIMITIVE2;

typedef struct _D3DHAL_DP2DRAWINDEXEDPRIMITIVE2 {
    D3DPRIMITIVETYPE primType;
    INT              BaseVertexOffset;      /* bytes */
    DWORD            MinIndex;
    DWORD            NumVertices;
    DWORD            StartIndexOffset;      /* bytes */
    DWORD            PrimitiveCount;
} D3DHAL_DP2DRAWINDEXEDPRIMITIVE2, *LPD3DHAL_DP2DRAWINDEXEDPRIMITIVE2;

/* Followed by optional segment floats and D3DRECTPATCH_INFO /
 * D3DTRIPATCH_INFO as selected by Flags. */
typedef struct _D3DHAL_DP2DRAWRECTPATCH {
    DWORD Handle;
    DWORD Flags;                /* RTPATCHFLAG_* */
} D3DHAL_DP2DRAWRECTPATCH, *LPD3DHAL_DP2DRAWRECTPATCH;

typedef struct _D3DHAL_DP2DRAWTRIPATCH {
    DWORD Handle;
    DWORD Flags;
} D3DHAL_DP2DRAWTRIPATCH, *LPD3DHAL_DP2DRAWTRIPATCH;

#define RTPATCHFLAG_HASSEGS         0x00000001L
#define RTPATCHFLAG_HASINFO         0x00000002L

typedef struct _D3DHAL_DP2VOLUMEBLT {
    DWORD  dwDDDestSurface;
    DWORD  dwDDSrcSurface;
    DWORD  dwDestX;
    DWORD  dwDestY;
    DWORD  dwDestZ;
    D3DBOX srcBox;
    DWORD  dwFlags;
} D3DHAL_DP2VOLUMEBLT, *LPD3DHAL_DP2VOLUMEBLT;

typedef struct _D3DHAL_DP2BUFFERBLT {
    DWORD    dwDDDestSurface;
    DWORD    dwDDSrcSurface;
    DWORD    dwOffset;          /* destination byte offset */
    D3DRANGE rSrc;
    DWORD    dwFlags;
} D3DHAL_DP2BUFFERBLT, *LPD3DHAL_DP2BUFFERBLT;

typedef struct _D3DHAL_DP2MULTIPLYTRANSFORM {
    D3DTRANSFORMSTATETYPE xfrmType;
    D3DMATRIX             matrix;
} D3DHAL_DP2MULTIPLYTRANSFORM, *LPD3DHAL_DP2MULTIPLYTRANSFORM;

typedef struct _D3DHAL_DP2ADDDIRTYRECT {
    DWORD dwSurface;
    RECTL rDirtyArea;
} D3DHAL_DP2ADDDIRTYRECT, *LPD3DHAL_DP2ADDDIRTYRECT;

typedef struct _D3DHAL_DP2ADDDIRTYBOX {
    DWORD  dwSurface;
    D3DBOX DirtyBox;
} D3DHAL_DP2ADDDIRTYBOX, *LPD3DHAL_DP2ADDDIRTYBOX;

/* --- DX9. Checked against windows-rs (WDK metadata) and the Windows SDK
 * d3dhal.h text; see SOURCES.md. --- */

/* Followed by dwNumVertexElements D3DVERTEXELEMENT9 (whether the count
 * includes D3DDECL_END is not pursued: docs/ddi/questions-settled.md 9). */
typedef struct _D3DHAL_DP2CREATEVERTEXSHADERDECL {
    DWORD dwHandle;
    DWORD dwNumVertexElements;
} D3DHAL_DP2CREATEVERTEXSHADERDECL, *LPD3DHAL_DP2CREATEVERTEXSHADERDECL;

/* Followed by dwSize bytes of vs_1_1 .. vs_3_0 tokens. */
typedef struct _D3DHAL_DP2CREATEVERTEXSHADERFUNC {
    DWORD dwHandle;
    DWORD dwSize;
} D3DHAL_DP2CREATEVERTEXSHADERFUNC, *LPD3DHAL_DP2CREATEVERTEXSHADERFUNC;

typedef D3DHAL_DP2SETVERTEXSHADERCONST D3DHAL_DP2SETVERTEXSHADERCONSTI;
typedef D3DHAL_DP2SETVERTEXSHADERCONST D3DHAL_DP2SETVERTEXSHADERCONSTB;
typedef D3DHAL_DP2SETPIXELSHADERCONST  D3DHAL_DP2SETPIXELSHADERCONSTI;
typedef D3DHAL_DP2SETPIXELSHADERCONST  D3DHAL_DP2SETPIXELSHADERCONSTB;

typedef RECT D3DHAL_DP2SETSCISSORRECT, *LPD3DHAL_DP2SETSCISSORRECT;

typedef struct _D3DHAL_DP2SETSTREAMSOURCE2 {
    DWORD dwStream;
    DWORD dwVBHandle;
    DWORD dwOffset;             /* bytes to the first vertex */
    DWORD dwStride;
} D3DHAL_DP2SETSTREAMSOURCE2, *LPD3DHAL_DP2SETSTREAMSOURCE2;

typedef struct _D3DHAL_DP2SETSTREAMSOURCEFREQ {
    DWORD dwStream;
    DWORD dwDivider;            /* D3DSTREAMSOURCE_INDEXEDDATA | n, ... */
} D3DHAL_DP2SETSTREAMSOURCEFREQ, *LPD3DHAL_DP2SETSTREAMSOURCEFREQ;

/* StretchRect. */
typedef struct _D3DHAL_DP2BLT {
    DWORD dwSource;
    RECTL rSource;
    DWORD dwSourceMipLevel;
    DWORD dwDest;
    RECTL rDest;
    DWORD dwDestMipLevel;
    DWORD Flags;                /* DP2BLT_* */
} D3DHAL_DP2BLT, *LPD3DHAL_DP2BLT;

#define DP2BLT_POINT                0x00000001L
#define DP2BLT_LINEAR               0x00000002L

typedef struct _D3DHAL_DP2COLORFILL {
    DWORD    dwSurface;
    RECTL    rRect;
    D3DCOLOR Color;
} D3DHAL_DP2COLORFILL, *LPD3DHAL_DP2COLORFILL;

/* UpdateSurface. */
typedef struct _D3DHAL_DP2SURFACEBLT {
    DWORD dwSource;
    RECTL rSource;
    DWORD dwSourceMipLevel;
    DWORD dwDest;
    RECTL rDest;
    DWORD dwDestMipLevel;
    DWORD Flags;
} D3DHAL_DP2SURFACEBLT, *LPD3DHAL_DP2SURFACEBLT;

typedef struct _D3DHAL_DP2CREATEQUERY {
    DWORD        dwQueryID;
    D3DQUERYTYPE QueryType;
} D3DHAL_DP2CREATEQUERY, *LPD3DHAL_DP2CREATEQUERY;

typedef struct _D3DHAL_DP2DELETEQUERY {
    DWORD dwQueryID;
} D3DHAL_DP2DELETEQUERY, *LPD3DHAL_DP2DELETEQUERY;

typedef struct _D3DHAL_DP2ISSUEQUERY {
    DWORD dwQueryID;
    DWORD dwFlags;              /* D3DISSUE_BEGIN / D3DISSUE_END */
} D3DHAL_DP2ISSUEQUERY, *LPD3DHAL_DP2ISSUEQUERY;

/*
 * Driver responses (docs/history/dp2-responses.md). After processing the
 * command buffer the driver may overwrite it with responses: each is a
 * D3DHAL_DP2RESPONSE header (bCommand = D3DDP2OP_RESPONSEQUERY or
 * D3DDP2OP_RESPONSECONTINUE) followed by wStateCount response records;
 * dwTotalSize covers header and payload so the runtime can skip it. The
 * driver returns ddrval = D3D_OK with the total size of the responses in
 * dwErrorOffset.
 */
typedef struct _D3DHAL_DP2RESPONSE {
    BYTE  bCommand;
    BYTE  bReserved;
    WORD  wStateCount;
    DWORD dwTotalSize;          /* including this header */
} D3DHAL_DP2RESPONSE, *LPD3DHAL_DP2RESPONSE;

/* Response record for a query, followed by dwSize bytes of result. */
typedef struct _D3DHAL_DP2RESPONSEQUERY {
    DWORD dwQueryID;
    DWORD dwSize;
} D3DHAL_DP2RESPONSEQUERY, *LPD3DHAL_DP2RESPONSEQUERY;

typedef struct _D3DHAL_DP2SETRENDERTARGET2 {
    DWORD RTIndex;
    DWORD hRenderTarget;
} D3DHAL_DP2SETRENDERTARGET2, *LPD3DHAL_DP2SETRENDERTARGET2;

typedef struct _D3DHAL_DP2SETDEPTHSTENCIL {
    DWORD hZBuffer;
} D3DHAL_DP2SETDEPTHSTENCIL, *LPD3DHAL_DP2SETDEPTHSTENCIL;

typedef struct _D3DHAL_DP2GENERATEMIPSUBLEVELS {
    DWORD                hSurface;
    D3DTEXTUREFILTERTYPE Filter;
} D3DHAL_DP2GENERATEMIPSUBLEVELS, *LPD3DHAL_DP2GENERATEMIPSUBLEVELS;

/* ------------------------------------------------------------------ */
/* DX7+ caps bits that only exist at the DDI                            */
/* ------------------------------------------------------------------ */
#ifndef D3DDEVCAPS_HWVERTEXBUFFER
#define D3DDEVCAPS_HWVERTEXBUFFER   0x02000000L /* driver-allocated VBs */
#endif
#ifndef D3DDEVCAPS_HWINDEXBUFFER
#define D3DDEVCAPS_HWINDEXBUFFER    0x04000000L /* driver-allocated IBs */
#endif
#ifndef D3DDEVCAPS_SUBVOLUMELOCK
#define D3DDEVCAPS_SUBVOLUMELOCK    0x08000000L
#endif
#ifndef D3DVTXPCAPS_NO_VSDT_UBYTE4
#define D3DVTXPCAPS_NO_VSDT_UBYTE4  0x00000080L
#endif

/* ------------------------------------------------------------------ */
/* GetDriverInfo2 (DX8+): GUID_GetDriverInfo2 == GUID_DDStereoMode     */
/* ------------------------------------------------------------------ */

/*
 * lpvData of DDHAL_GETDRIVERINFODATA starts with this header; the driver's
 * answer overwrites it (it is the start of the reply buffer). The size the
 * runtime wants is gdi2.dwExpectedSize, not the outer dwExpectedSize. A
 * real DDSTEREOMODE request is told apart by dwMagic (DDSTEREOMODE.dwHeight)
 * not being D3DGDI2_MAGIC.
 */
typedef struct _DD_GETDRIVERINFO2DATA {
    DWORD dwReserved;
    DWORD dwMagic;              /* D3DGDI2_MAGIC */
    DWORD dwType;               /* D3DGDI2_TYPE_* */
    DWORD dwExpectedSize;
} DD_GETDRIVERINFO2DATA;

#define D3DGDI2_MAGIC                       0xFFFFFFFFUL

#define D3DGDI2_TYPE_GETD3DCAPS8            0x00000001UL  /* D3DCAPS8 */
#define D3DGDI2_TYPE_GETFORMATCOUNT         0x00000002UL  /* DD_GETFORMATCOUNTDATA */
#define D3DGDI2_TYPE_GETFORMAT              0x00000003UL  /* DD_GETFORMATDATA */
#define D3DGDI2_TYPE_DXVERSION              0x00000004UL  /* DD_DXVERSION */
#define D3DGDI2_TYPE_GETD3DCAPS9            0x00000010UL  /* D3DCAPS9 */
#define D3DGDI2_TYPE_GETEXTENDEDMODECOUNT   0x00000011UL
#define D3DGDI2_TYPE_GETEXTENDEDMODE        0x00000012UL
#define D3DGDI2_TYPE_GETADAPTERGROUP        0x00000013UL
#define D3DGDI2_TYPE_GETMULTISAMPLEQUALITYLEVELS 0x00000016UL
#define D3DGDI2_TYPE_DEFERRED_AGP_AWARE     0x00000018UL  /* NT only */
#define D3DGDI2_TYPE_FREE_DEFERRED_AGP      0x00000019UL  /* NT only */
#define D3DGDI2_TYPE_DEFER_AGP_FREES        0x00000020UL
#define D3DGDI2_TYPE_GETD3DQUERYCOUNT       0x00000021UL
#define D3DGDI2_TYPE_GETD3DQUERY            0x00000022UL
#define D3DGDI2_TYPE_GETDDIVERSION          0x00000023UL  /* DD_GETDDIVERSIONDATA */

/* DDI version a DX9 driver reports in DD_GETDDIVERSIONDATA.dwDDIVersion
 * (ReactOS, windows-rs and the SDK text agree on 4). */
#define DX9_DDI_VERSION 4

/* Is this GUID_GetDriverInfo2 call a GetDriverInfo2 request (else a
 * stereo mode query)? */
#define D3DGDI_IS_GDI2(pgdid) \
    (((DD_GETDRIVERINFO2DATA *)((pgdid)->lpvData))->dwMagic == D3DGDI2_MAGIC)

typedef struct _DD_GETFORMATCOUNTDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwFormatCount;    /* out */
    DWORD                 dwReserved;
} DD_GETFORMATCOUNTDATA;

typedef struct _DD_GETFORMATDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwFormatIndex;    /* in */
    DDPIXELFORMAT         format;           /* out: DDPF_D3DFORMAT entry */
} DD_GETFORMATDATA;

typedef struct _DD_DXVERSION {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwDXVersion;      /* in: DD_RUNTIME_VERSION-style */
    DWORD                 dwReserved;
} DD_DXVERSION;

typedef struct _DD_DEFERRED_AGP_AWARE_DATA {
    DD_GETDRIVERINFO2DATA gdi2;
} DD_DEFERRED_AGP_AWARE_DATA;

typedef struct _DD_FREE_DEFERRED_AGP_DATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwProcessId;
} DD_FREE_DEFERRED_AGP_DATA;

typedef struct _DD_GETEXTENDEDMODECOUNTDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwModeCount;
    DWORD                 dwReserved;
} DD_GETEXTENDEDMODECOUNTDATA;

typedef struct _DD_GETEXTENDEDMODEDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwModeIndex;
    D3DDISPLAYMODE        mode;
} DD_GETEXTENDEDMODEDATA;

typedef struct _DD_GETADAPTERGROUPDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    ULONG_PTR             ulUniqueAdapterGroupId;
    DWORD                 dwReserved1;
    DWORD                 dwReserved2;
} DD_GETADAPTERGROUPDATA;

/* The DDK declares the bit-fields as BOOL bFlip:1 and D3DMULTISAMPLE_TYPE
 * MSType:31; with MS bit-field layout (the MinGW default) unsigned int
 * gives the same single 32-bit unit (checked bit-for-bit by ddi-check). */
typedef struct _DD_MULTISAMPLEQUALITYLEVELSDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    D3DFORMAT             Format;
    unsigned int          bFlip  : 1;
    unsigned int          MSType : 31;      /* D3DMULTISAMPLE_TYPE */
    DWORD                 QualityLevels;    /* out */
} DD_MULTISAMPLEQUALITYLEVELSDATA;

typedef struct _DD_GETD3DQUERYCOUNTDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwNumQueries;
} DD_GETD3DQUERYCOUNTDATA;

typedef struct _DD_GETD3DQUERYDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DDI_ANON union {
        DWORD        dwQueryIndex;      /* in */
        D3DQUERYTYPE QueryType;         /* out */
    };
} DD_GETD3DQUERYDATA;

typedef struct _DD_GETDDIVERSIONDATA {
    DD_GETDRIVERINFO2DATA gdi2;
    DWORD                 dwDXVersion;      /* in */
    DWORD                 dwDDIVersion;     /* out: DX9_DDI_VERSION */
} DD_GETDDIVERSIONDATA;

DDI_EXTERN_C_END

#endif /* NV_D3DHAL9X_H */
