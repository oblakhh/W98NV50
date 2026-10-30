/*
 * ddrawi9x.h - DirectDraw HAL interface, Windows 9x flavour (the content of
 * the DDK's ddrawi.h and the 9x parts of dmemmgr.h that a 32-bit HAL DLL
 * needs), at the level of the DirectX 9.0c runtime for Windows 9x.
 *
 * Part of nvlegacy (MIT licence). Independently written from the documented
 * interface; every group is listed with the reference(s) it was checked
 * against in hal32/ddi/SOURCES.md, and its layout is asserted in
 * hal32/ddi/tests/layout.c and diffed against the references by
 * `make ddi-check`.
 *
 * Runtime-private structures (DDRAWI_*) are given in full where the
 * references agree, because the HAL reads fields deep inside them
 * (e.g. DDRAWI_DDRAWSURFACE_MORE.dwSurfaceHandle). Fields named
 * *Reserved* / *Unused* / *Obsolete* belong to the runtime unless the
 * comment says "for the display driver".
 *
 * Win9x versus NT: the DDK's ddrawi.h is shared by both and switches some
 * layouts on WIN95. This header is always the WIN95 layout (notably
 * DDRAWI_DDRAWSURFACE_MORE has no dmiDDrawReserved7).
 */
#ifndef NV_DDRAWI9X_H
#define NV_DDRAWI9X_H

#include "ddi9x_base.h"
#include "ddhandoff9x.h"

DDI_EXTERN_C_BEGIN

/* ------------------------------------------------------------------ */
/* Basic types                                                         */
/* ------------------------------------------------------------------ */

/* A linear (flat 32-bit) address of video memory, as seen by the CPU. */
typedef ULONG_PTR FLATPTR;

/* The runtime's heap manager object; opaque to the HAL. */
typedef struct _VMEMHEAP *LPVMEMHEAP;

typedef struct _DD32BITDRIVERDATA *LPDD32BITDRIVERDATA;
typedef struct _DDVERSIONDATA *LPDDVERSIONDATA;
typedef DCICMD *LPDCICMD;

/* Entry point named in DD32BITDRIVERDATA.szEntryPoint. Its DWORD result is
 * stored by the runtime and handed back in DDHAL_GETHEAPALIGNMENTDATA
 * dwInstance and DDHAL_GETDRIVERINFODATA.dwContext (see SOURCES.md). */
typedef DWORD (DDI_CB *LPDD32BITDRIVERINIT)(DWORD dwContext);

/* Forward declarations of the runtime's objects. */
typedef struct _DDHALINFO *LPDDHALINFO;
typedef struct _DDHAL_CALLBACKS *LPDDHAL_CALLBACKS;   /* runtime-private */
typedef struct _DDRAWI_DIRECTDRAW_INT *LPDDRAWI_DIRECTDRAW_INT;
typedef struct _DDRAWI_DIRECTDRAW_LCL *LPDDRAWI_DIRECTDRAW_LCL;
typedef struct _DDRAWI_DIRECTDRAW_GBL *LPDDRAWI_DIRECTDRAW_GBL;
typedef struct _DDRAWI_DDRAWSURFACE_INT *LPDDRAWI_DDRAWSURFACE_INT;
typedef struct _DDRAWI_DDRAWSURFACE_LCL *LPDDRAWI_DDRAWSURFACE_LCL;
typedef struct _DDRAWI_DDRAWSURFACE_GBL *LPDDRAWI_DDRAWSURFACE_GBL;
typedef struct _DDRAWI_DDRAWSURFACE_MORE *LPDDRAWI_DDRAWSURFACE_MORE;
typedef struct _DDRAWI_DDRAWSURFACE_GBL_MORE *LPDDRAWI_DDRAWSURFACE_GBL_MORE;
typedef struct _DDRAWI_DDRAWPALETTE_INT *LPDDRAWI_DDRAWPALETTE_INT;
typedef struct _DDRAWI_DDRAWPALETTE_LCL *LPDDRAWI_DDRAWPALETTE_LCL;
typedef struct _DDRAWI_DDRAWPALETTE_GBL *LPDDRAWI_DDRAWPALETTE_GBL;
typedef struct _DDRAWI_DDRAWCLIPPER_INT *LPDDRAWI_DDRAWCLIPPER_INT;
typedef struct _DDRAWI_DDRAWCLIPPER_LCL *LPDDRAWI_DDRAWCLIPPER_LCL;
typedef struct _DDRAWI_DDRAWCLIPPER_GBL *LPDDRAWI_DDRAWCLIPPER_GBL;
typedef struct _DDRAWI_DDVIDEOPORT_INT *LPDDRAWI_DDVIDEOPORT_INT;
typedef struct _DDRAWI_DDVIDEOPORT_LCL *LPDDRAWI_DDVIDEOPORT_LCL;
typedef struct _DDRAWI_DDMOTIONCOMP_INT *LPDDRAWI_DDMOTIONCOMP_INT;
typedef struct _DDRAWI_DDMOTIONCOMP_LCL *LPDDRAWI_DDMOTIONCOMP_LCL;
/* Video port and kernel-mode interface caps: we never expose these, so
 * they stay opaque (dvp.h / ddkernel.h in the DDK). */
typedef struct _DDVIDEOPORTCAPS *LPDDVIDEOPORTCAPS;
typedef struct _DDKERNELCAPS *LPDDKERNELCAPS;

#define DDAPI WINAPI

/* ------------------------------------------------------------------ */
/* Return codes of every DDHAL callback                                */
/* ------------------------------------------------------------------ */
#define DDHAL_DRIVER_NOTHANDLED     0x00000000L
#define DDHAL_DRIVER_HANDLED        0x00000001L
#define DDHAL_DRIVER_NOCKEYHW       0x00000002L

/* Special fpVidMem values a CreateSurface callback may return to have the
 * runtime allocate the memory (dwBlockSizeX/Y resp. dwLinearSize valid). */
#define DDHAL_PLEASEALLOC_BLOCKSIZE 0x00000002L
#define DDHAL_PLEASEALLOC_LINEARSIZE 0x00000003L
#define DDHAL_PLEASEALLOC_USERMEM   0x00000004L

/* WaitForVerticalBlank: runtime-internal "is in vblank?" test request. */
#define DDWAITVB_I_TESTVB           0x80000006L

/* Surface caps the runtime uses for D3D buffers. */
#define DDSCAPS_EXECUTEBUFFER       DDSCAPS_RESERVED2
#define DDSCAPS2_VERTEXBUFFER       DDSCAPS2_RESERVED1
#define DDSCAPS2_COMMANDBUFFER      DDSCAPS2_RESERVED2
#define DDSCAPS2_INDEXBUFFER        DDSCAPS2_RESERVED3
#define DDSCAPS3_VIDEO              DDSCAPS3_RESERVED2

/* Surface caps for which DDHALINFO alignment values may be given. */
#define DDHAL_ALIGNVALIDCAPS (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_EXECUTEBUFFER | \
                              DDSCAPS_OVERLAY | DDSCAPS_TEXTURE | \
                              DDSCAPS_ZBUFFER | DDSCAPS_ALPHA | DDSCAPS_FLIP)

#define MAX_PALETTE_SIZE            256
#define MAX_AUTOFLIP_BUFFERS        10

/* ------------------------------------------------------------------ */
/* Video memory description                                            */
/* ------------------------------------------------------------------ */

/* Mode table entry handed over in DDHALINFO.lpModeInfo. */
typedef struct _DDHALMODEINFO {
    DWORD dwWidth;
    DWORD dwHeight;
    LONG  lPitch;
    DWORD dwBPP;
    WORD  wFlags;               /* DDMODEINFO_* */
    WORD  wRefreshRate;         /* 0 = adapter default */
    DWORD dwRBitMask;
    DWORD dwGBitMask;
    DWORD dwBBitMask;
    DWORD dwAlphaBitMask;
} DDHALMODEINFO, *LPDDHALMODEINFO;

#define DDMODEINFO_PALETTIZED       0x0001
#define DDMODEINFO_MODEX            0x0002
#define DDMODEINFO_UNSUPPORTED      0x0004
#define DDMODEINFO_STANDARDVGA      0x0008
#define DDMODEINFO_MAXREFRESH       0x0010
#define DDMODEINFO_STEREO           0x0020

/* One video memory heap. */
typedef struct _VIDMEM {
    DWORD   dwFlags;            /* VIDMEM_* */
    FLATPTR fpStart;            /* first byte of the heap */
    DDI_ANON union {
        FLATPTR fpEnd;          /* linear heap: last byte (inclusive) */
        DWORD   dwWidth;        /* rectangular heap: width in bytes */
    };
    DDSCAPS ddsCaps;            /* surface types that must NOT go here */
    DDSCAPS ddsCapsAlt;         /* ... when no other heap fits */
    DDI_ANON union {
        LPVMEMHEAP lpHeap;      /* filled in by the runtime */
        DWORD      dwHeight;    /* rectangular heap: height */
    };
} VIDMEM, *LPVIDMEM;

#define VIDMEM_ISLINEAR             0x00000001L
#define VIDMEM_ISRECTANGULAR        0x00000002L
#define VIDMEM_ISHEAP               0x00000004L
#define VIDMEM_ISNONLOCAL           0x00000008L
#define VIDMEM_ISWC                 0x00000010L
#define VIDMEM_HEAPDISABLED         0x00000020L

typedef struct _VIDMEMINFO {
    FLATPTR       fpPrimary;    /* linear address of the visible surface */
    DWORD         dwFlags;
    DWORD         dwDisplayWidth;
    DWORD         dwDisplayHeight;
    LONG          lDisplayPitch;
    DDPIXELFORMAT ddpfDisplay;
    DWORD         dwOffscreenAlign;
    DWORD         dwOverlayAlign;
    DWORD         dwTextureAlign;
    DWORD         dwZBufferAlign;
    DWORD         dwAlphaAlign;
    DWORD         dwNumHeaps;
    LPVIDMEM      pvmList;
} VIDMEMINFO, *LPVIDMEMINFO;

typedef struct _HEAPALIAS {
    FLATPTR fpVidMem;
    LPVOID  lpAlias;
    DWORD   dwAliasSize;
} HEAPALIAS, *LPHEAPALIAS;

typedef struct _HEAPALIASINFO {
    DWORD       dwRefCnt;
    DWORD       dwFlags;
    DWORD       dwNumHeaps;
    LPHEAPALIAS lpAliases;
} HEAPALIASINFO, *LPHEAPALIASINFO;

#define HEAPALIASINFO_MAPPEDREAL    0x00000001L
#define HEAPALIASINFO_MAPPEDDUMMY   0x00000002L

/* Extended heap alignment (dmemmgr.h), answered via GetHeapAlignment.
 * The DDK wraps the union in a struct; a plain union has the same size,
 * layout and member names and avoids a struct without named members. */
typedef union _SURFACEALIGNMENT {
    struct {
        DWORD dwStartAlignment;
        DWORD dwPitchAlignment;
        DWORD dwFlags;              /* SURFACEALIGN_* (DX7+) */
        DWORD dwReserved2;
    } Linear;
    struct {
        DWORD dwXAlignment;
        DWORD dwYAlignment;
        DWORD dwFlags;
        DWORD dwReserved2;
    } Rectangular;
} SURFACEALIGNMENT, *LPSURFACEALIGNMENT;

#define SURFACEALIGN_DISCARDABLE    0x00000001L

typedef struct _HEAPALIGNMENT {
    DWORD            dwSize;
    DDSCAPS          ddsCaps;       /* which of the members below are valid */
    DWORD            dwReserved;
    SURFACEALIGNMENT ExecuteBuffer;
    SURFACEALIGNMENT Overlay;
    SURFACEALIGNMENT Texture;
    SURFACEALIGNMENT ZBuffer;
    SURFACEALIGNMENT AlphaBuffer;
    SURFACEALIGNMENT Offscreen;
    SURFACEALIGNMENT FlipTarget;
} HEAPALIGNMENT, *LPHEAPALIGNMENT;

/* ------------------------------------------------------------------ */
/* Capabilities                                                        */
/* ------------------------------------------------------------------ */

/* Core caps: the driver-reported part of DDCAPS, in DDHALINFO.ddCaps. */
typedef struct _DDCORECAPS {
    DWORD   dwSize;
    DWORD   dwCaps;                 /* DDCAPS_* */
    DWORD   dwCaps2;                /* DDCAPS2_* */
    DWORD   dwCKeyCaps;
    DWORD   dwFXCaps;
    DWORD   dwFXAlphaCaps;
    DWORD   dwPalCaps;
    DWORD   dwSVCaps;
    DWORD   dwAlphaBltConstBitDepths;
    DWORD   dwAlphaBltPixelBitDepths;
    DWORD   dwAlphaBltSurfaceBitDepths;
    DWORD   dwAlphaOverlayConstBitDepths;
    DWORD   dwAlphaOverlayPixelBitDepths;
    DWORD   dwAlphaOverlaySurfaceBitDepths;
    DWORD   dwZBufferBitDepths;     /* DDBD_* */
    DWORD   dwVidMemTotal;
    DWORD   dwVidMemFree;
    DWORD   dwMaxVisibleOverlays;
    DWORD   dwCurrVisibleOverlays;
    DWORD   dwNumFourCCCodes;
    DWORD   dwAlignBoundarySrc;
    DWORD   dwAlignSizeSrc;
    DWORD   dwAlignBoundaryDest;
    DWORD   dwAlignSizeDest;
    DWORD   dwAlignStrideAlign;
    DWORD   dwRops[DD_ROP_SPACE];
    DDSCAPS ddsCaps;
    DWORD   dwMinOverlayStretch;
    DWORD   dwMaxOverlayStretch;
    DWORD   dwMinLiveVideoStretch;
    DWORD   dwMaxLiveVideoStretch;
    DWORD   dwMinHwCodecStretch;
    DWORD   dwMaxHwCodecStretch;
    DWORD   dwReserved1;
    DWORD   dwReserved2;
    DWORD   dwReserved3;
    /* system memory -> video memory blits */
    DWORD   dwSVBCaps;
    DWORD   dwSVBCKeyCaps;
    DWORD   dwSVBFXCaps;
    DWORD   dwSVBRops[DD_ROP_SPACE];
    /* video memory -> system memory blits */
    DWORD   dwVSBCaps;
    DWORD   dwVSBCKeyCaps;
    DWORD   dwVSBFXCaps;
    DWORD   dwVSBRops[DD_ROP_SPACE];
    /* system memory -> system memory blits */
    DWORD   dwSSBCaps;
    DWORD   dwSSBCKeyCaps;
    DWORD   dwSSBFXCaps;
    DWORD   dwSSBRops[DD_ROP_SPACE];
    /* DirectX 5 */
    DWORD   dwMaxVideoPorts;
    DWORD   dwCurrVideoPorts;
    DWORD   dwSVBCaps2;
} DDCORECAPS, *LPDDCORECAPS;

/* GUID_NonLocalVidMemCaps reply (AGP memory blit caps). */
typedef struct _DDNONLOCALVIDMEMCAPS {
    DWORD dwSize;
    DWORD dwNLVBCaps;
    DWORD dwNLVBCaps2;
    DWORD dwNLVBCKeyCaps;
    DWORD dwNLVBFXCaps;
    DWORD dwNLVBRops[DD_ROP_SPACE];
} DDNONLOCALVIDMEMCAPS, *LPDDNONLOCALVIDMEMCAPS;

/* GUID_DDMoreSurfaceCaps reply. Variable size: the array has one entry per
 * heap in DDHALINFO.vmiData (dwNumHeaps entries in total). */
typedef struct _DDMORESURFACECAPS {
    DWORD     dwSize;
    DDSCAPSEX ddsCapsMore;
    struct tagExtendedHeapRestrictions {
        DDSCAPSEX ddsCapsEx;
        DDSCAPSEX ddsCapsExAlt;
    } ddsExtendedHeapRestrictions[1];
} DDMORESURFACECAPS, *LPDDMORESURFACECAPS;

/* GUID_DDStereoMode request; shares its GUID with GetDriverInfo2, told
 * apart by dwHeight == D3DGDI2_MAGIC (see d3dhal9x.h). */
typedef struct _DDSTEREOMODE {
    DWORD dwSize;
    DWORD dwHeight;
    DWORD dwWidth;
    DWORD dwBpp;
    DWORD dwRefreshRate;
    BOOL  bSupported;
} DDSTEREOMODE, *LPDDSTEREOMODE;

/* ------------------------------------------------------------------ */
/* Callback tables                                                     */
/* ------------------------------------------------------------------ */

typedef struct _DDHAL_DESTROYDRIVERDATA *LPDDHAL_DESTROYDRIVERDATA;
typedef struct _DDHAL_CREATESURFACEDATA *LPDDHAL_CREATESURFACEDATA;
typedef struct _DDHAL_DRVSETCOLORKEYDATA *LPDDHAL_DRVSETCOLORKEYDATA;
typedef struct _DDHAL_SETMODEDATA *LPDDHAL_SETMODEDATA;
typedef struct _DDHAL_WAITFORVERTICALBLANKDATA *LPDDHAL_WAITFORVERTICALBLANKDATA;
typedef struct _DDHAL_CANCREATESURFACEDATA *LPDDHAL_CANCREATESURFACEDATA;
typedef struct _DDHAL_CREATEPALETTEDATA *LPDDHAL_CREATEPALETTEDATA;
typedef struct _DDHAL_GETSCANLINEDATA *LPDDHAL_GETSCANLINEDATA;
typedef struct _DDHAL_SETEXCLUSIVEMODEDATA *LPDDHAL_SETEXCLUSIVEMODEDATA;
typedef struct _DDHAL_FLIPTOGDISURFACEDATA *LPDDHAL_FLIPTOGDISURFACEDATA;

typedef DWORD (DDI_CB *LPDDHAL_DESTROYDRIVER)(LPDDHAL_DESTROYDRIVERDATA);
typedef DWORD (DDI_CB *LPDDHAL_CREATESURFACE)(LPDDHAL_CREATESURFACEDATA);
typedef DWORD (DDI_CB *LPDDHAL_SETCOLORKEY)(LPDDHAL_DRVSETCOLORKEYDATA);
typedef DWORD (DDI_CB *LPDDHAL_SETMODE)(LPDDHAL_SETMODEDATA);
typedef DWORD (DDI_CB *LPDDHAL_WAITFORVERTICALBLANK)(LPDDHAL_WAITFORVERTICALBLANKDATA);
typedef DWORD (DDI_CB *LPDDHAL_CANCREATESURFACE)(LPDDHAL_CANCREATESURFACEDATA);
typedef DWORD (DDI_CB *LPDDHAL_CREATEPALETTE)(LPDDHAL_CREATEPALETTEDATA);
typedef DWORD (DDI_CB *LPDDHAL_GETSCANLINE)(LPDDHAL_GETSCANLINEDATA);
typedef DWORD (DDI_CB *LPDDHAL_SETEXCLUSIVEMODE)(LPDDHAL_SETEXCLUSIVEMODEDATA);
typedef DWORD (DDI_CB *LPDDHAL_FLIPTOGDISURFACE)(LPDDHAL_FLIPTOGDISURFACEDATA);

/* DirectDraw object callbacks (DDHALINFO.lpDDCallbacks). */
typedef struct _DDHAL_DDCALLBACKS {
    DWORD                        dwSize;
    DWORD                        dwFlags;   /* DDHAL_CB32_* */
    LPDDHAL_DESTROYDRIVER        DestroyDriver;
    LPDDHAL_CREATESURFACE        CreateSurface;
    LPDDHAL_SETCOLORKEY          SetColorKey;
    LPDDHAL_SETMODE              SetMode;
    LPDDHAL_WAITFORVERTICALBLANK WaitForVerticalBlank;
    LPDDHAL_CANCREATESURFACE     CanCreateSurface;
    LPDDHAL_CREATEPALETTE        CreatePalette;
    LPDDHAL_GETSCANLINE          GetScanLine;
    /* DirectX 2 */
    LPDDHAL_SETEXCLUSIVEMODE     SetExclusiveMode;
    LPDDHAL_FLIPTOGDISURFACE     FlipToGDISurface;
} DDHAL_DDCALLBACKS, *LPDDHAL_DDCALLBACKS;

#define DDCALLBACKSSIZE_V1 (offsetof(DDHAL_DDCALLBACKS, SetExclusiveMode))
#define DDCALLBACKSSIZE    sizeof(DDHAL_DDCALLBACKS)

#define DDHAL_CB32_DESTROYDRIVER        0x00000001L
#define DDHAL_CB32_CREATESURFACE        0x00000002L
#define DDHAL_CB32_SETCOLORKEY          0x00000004L
#define DDHAL_CB32_SETMODE              0x00000008L
#define DDHAL_CB32_WAITFORVERTICALBLANK 0x00000010L
#define DDHAL_CB32_CANCREATESURFACE     0x00000020L
#define DDHAL_CB32_CREATEPALETTE        0x00000040L
#define DDHAL_CB32_GETSCANLINE          0x00000080L
#define DDHAL_CB32_SETEXCLUSIVEMODE     0x00000100L
#define DDHAL_CB32_FLIPTOGDISURFACE     0x00000200L

typedef struct _DDHAL_DESTROYSURFACEDATA *LPDDHAL_DESTROYSURFACEDATA;
typedef struct _DDHAL_FLIPDATA *LPDDHAL_FLIPDATA;
typedef struct _DDHAL_SETCLIPLISTDATA *LPDDHAL_SETCLIPLISTDATA;
typedef struct _DDHAL_LOCKDATA *LPDDHAL_LOCKDATA;
typedef struct _DDHAL_UNLOCKDATA *LPDDHAL_UNLOCKDATA;
typedef struct _DDHAL_BLTDATA *LPDDHAL_BLTDATA;
typedef struct _DDHAL_SETCOLORKEYDATA *LPDDHAL_SETCOLORKEYDATA;
typedef struct _DDHAL_ADDATTACHEDSURFACEDATA *LPDDHAL_ADDATTACHEDSURFACEDATA;
typedef struct _DDHAL_GETBLTSTATUSDATA *LPDDHAL_GETBLTSTATUSDATA;
typedef struct _DDHAL_GETFLIPSTATUSDATA *LPDDHAL_GETFLIPSTATUSDATA;
typedef struct _DDHAL_UPDATEOVERLAYDATA *LPDDHAL_UPDATEOVERLAYDATA;
typedef struct _DDHAL_SETOVERLAYPOSITIONDATA *LPDDHAL_SETOVERLAYPOSITIONDATA;
typedef struct _DDHAL_SETPALETTEDATA *LPDDHAL_SETPALETTEDATA;

typedef DWORD (DDI_CB *LPDDHALSURFCB_DESTROYSURFACE)(LPDDHAL_DESTROYSURFACEDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_FLIP)(LPDDHAL_FLIPDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_SETCLIPLIST)(LPDDHAL_SETCLIPLISTDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_LOCK)(LPDDHAL_LOCKDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_UNLOCK)(LPDDHAL_UNLOCKDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_BLT)(LPDDHAL_BLTDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_SETCOLORKEY)(LPDDHAL_SETCOLORKEYDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_ADDATTACHEDSURFACE)(LPDDHAL_ADDATTACHEDSURFACEDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_GETBLTSTATUS)(LPDDHAL_GETBLTSTATUSDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_GETFLIPSTATUS)(LPDDHAL_GETFLIPSTATUSDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_UPDATEOVERLAY)(LPDDHAL_UPDATEOVERLAYDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_SETOVERLAYPOSITION)(LPDDHAL_SETOVERLAYPOSITIONDATA);
typedef DWORD (DDI_CB *LPDDHALSURFCB_SETPALETTE)(LPDDHAL_SETPALETTEDATA);

/* DirectDrawSurface callbacks (DDHALINFO.lpDDSurfaceCallbacks). */
typedef struct _DDHAL_DDSURFACECALLBACKS {
    DWORD                            dwSize;
    DWORD                            dwFlags;   /* DDHAL_SURFCB32_* */
    LPDDHALSURFCB_DESTROYSURFACE     DestroySurface;
    LPDDHALSURFCB_FLIP               Flip;
    LPDDHALSURFCB_SETCLIPLIST        SetClipList;
    LPDDHALSURFCB_LOCK               Lock;
    LPDDHALSURFCB_UNLOCK             Unlock;
    LPDDHALSURFCB_BLT                Blt;
    LPDDHALSURFCB_SETCOLORKEY        SetColorKey;
    LPDDHALSURFCB_ADDATTACHEDSURFACE AddAttachedSurface;
    LPDDHALSURFCB_GETBLTSTATUS       GetBltStatus;
    LPDDHALSURFCB_GETFLIPSTATUS      GetFlipStatus;
    LPDDHALSURFCB_UPDATEOVERLAY      UpdateOverlay;
    LPDDHALSURFCB_SETOVERLAYPOSITION SetOverlayPosition;
    LPVOID                           reserved4;
    LPDDHALSURFCB_SETPALETTE         SetPalette;
} DDHAL_DDSURFACECALLBACKS, *LPDDHAL_DDSURFACECALLBACKS;

#define DDSURFACECALLBACKSSIZE sizeof(DDHAL_DDSURFACECALLBACKS)

#define DDHAL_SURFCB32_DESTROYSURFACE       0x00000001L
#define DDHAL_SURFCB32_FLIP                 0x00000002L
#define DDHAL_SURFCB32_SETCLIPLIST          0x00000004L
#define DDHAL_SURFCB32_LOCK                 0x00000008L
#define DDHAL_SURFCB32_UNLOCK               0x00000010L
#define DDHAL_SURFCB32_BLT                  0x00000020L
#define DDHAL_SURFCB32_SETCOLORKEY          0x00000040L
#define DDHAL_SURFCB32_ADDATTACHEDSURFACE   0x00000080L
#define DDHAL_SURFCB32_GETBLTSTATUS         0x00000100L
#define DDHAL_SURFCB32_GETFLIPSTATUS        0x00000200L
#define DDHAL_SURFCB32_UPDATEOVERLAY        0x00000400L
#define DDHAL_SURFCB32_SETOVERLAYPOSITION   0x00000800L
#define DDHAL_SURFCB32_RESERVED4            0x00001000L
#define DDHAL_SURFCB32_SETPALETTE           0x00002000L

typedef struct _DDHAL_DESTROYPALETTEDATA *LPDDHAL_DESTROYPALETTEDATA;
typedef struct _DDHAL_SETENTRIESDATA *LPDDHAL_SETENTRIESDATA;

typedef DWORD (DDI_CB *LPDDHALPALCB_DESTROYPALETTE)(LPDDHAL_DESTROYPALETTEDATA);
typedef DWORD (DDI_CB *LPDDHALPALCB_SETENTRIES)(LPDDHAL_SETENTRIESDATA);

/* DirectDrawPalette callbacks (DDHALINFO.lpDDPaletteCallbacks). */
typedef struct _DDHAL_DDPALETTECALLBACKS {
    DWORD                       dwSize;
    DWORD                       dwFlags;    /* DDHAL_PALCB32_* */
    LPDDHALPALCB_DESTROYPALETTE DestroyPalette;
    LPDDHALPALCB_SETENTRIES     SetEntries;
} DDHAL_DDPALETTECALLBACKS, *LPDDHAL_DDPALETTECALLBACKS;

#define DDPALETTECALLBACKSSIZE sizeof(DDHAL_DDPALETTECALLBACKS)

#define DDHAL_PALCB32_DESTROYPALETTE    0x00000001L
#define DDHAL_PALCB32_SETENTRIES        0x00000002L

/* Execute buffer callbacks (DDHALINFO.lpDDExeBufCallbacks). DX7+ runtimes
 * also allocate vertex/command/index buffers through these. */
typedef DWORD (DDI_CB *LPDDHALEXEBUFCB_CANCREATEEXEBUF)(LPDDHAL_CANCREATESURFACEDATA);
typedef DWORD (DDI_CB *LPDDHALEXEBUFCB_CREATEEXEBUF)(LPDDHAL_CREATESURFACEDATA);
typedef DWORD (DDI_CB *LPDDHALEXEBUFCB_DESTROYEXEBUF)(LPDDHAL_DESTROYSURFACEDATA);
typedef DWORD (DDI_CB *LPDDHALEXEBUFCB_LOCKEXEBUF)(LPDDHAL_LOCKDATA);
typedef DWORD (DDI_CB *LPDDHALEXEBUFCB_UNLOCKEXEBUF)(LPDDHAL_UNLOCKDATA);

typedef struct _DDHAL_DDEXEBUFCALLBACKS {
    DWORD                           dwSize;
    DWORD                           dwFlags;    /* DDHAL_EXEBUFCB32_* */
    LPDDHALEXEBUFCB_CANCREATEEXEBUF CanCreateExecuteBuffer;
    LPDDHALEXEBUFCB_CREATEEXEBUF    CreateExecuteBuffer;
    LPDDHALEXEBUFCB_DESTROYEXEBUF   DestroyExecuteBuffer;
    LPDDHALEXEBUFCB_LOCKEXEBUF      LockExecuteBuffer;
    LPDDHALEXEBUFCB_UNLOCKEXEBUF    UnlockExecuteBuffer;
} DDHAL_DDEXEBUFCALLBACKS, *LPDDHAL_DDEXEBUFCALLBACKS;

#define DDEXEBUFCALLBACKSSIZE sizeof(DDHAL_DDEXEBUFCALLBACKS)

#define DDHAL_EXEBUFCB32_CANCREATEEXEBUF    0x00000001L
#define DDHAL_EXEBUFCB32_CREATEEXEBUF       0x00000002L
#define DDHAL_EXEBUFCB32_DESTROYEXEBUF      0x00000004L
#define DDHAL_EXEBUFCB32_LOCKEXEBUF         0x00000008L
#define DDHAL_EXEBUFCB32_UNLOCKEXEBUF       0x00000010L

typedef struct _DDHAL_GETAVAILDRIVERMEMORYDATA *LPDDHAL_GETAVAILDRIVERMEMORYDATA;
typedef struct _DDHAL_UPDATENONLOCALHEAPDATA *LPDDHAL_UPDATENONLOCALHEAPDATA;
typedef struct _DDHAL_GETHEAPALIGNMENTDATA *LPDDHAL_GETHEAPALIGNMENTDATA;

typedef DWORD (DDI_CB *LPDDHAL_GETAVAILDRIVERMEMORY)(LPDDHAL_GETAVAILDRIVERMEMORYDATA);
typedef DWORD (DDI_CB *LPDDHAL_UPDATENONLOCALHEAP)(LPDDHAL_UPDATENONLOCALHEAPDATA);
typedef DWORD (DDI_CB *LPDDHAL_GETHEAPALIGNMENT)(LPDDHAL_GETHEAPALIGNMENTDATA);

/* GUID_MiscellaneousCallbacks reply (DX5+). */
typedef struct _DDHAL_DDMISCELLANEOUSCALLBACKS {
    DWORD                        dwSize;
    DWORD                        dwFlags;   /* DDHAL_MISCCB32_* */
    LPDDHAL_GETAVAILDRIVERMEMORY GetAvailDriverMemory;
    LPDDHAL_UPDATENONLOCALHEAP   UpdateNonLocalHeap;
    LPDDHAL_GETHEAPALIGNMENT     GetHeapAlignment;
    LPDDHALSURFCB_GETBLTSTATUS   GetSysmemBltStatus;
} DDHAL_DDMISCELLANEOUSCALLBACKS, *LPDDHAL_DDMISCELLANEOUSCALLBACKS;

#define DDMISCELLANEOUSCALLBACKSSIZE sizeof(DDHAL_DDMISCELLANEOUSCALLBACKS)

#define DDHAL_MISCCB32_GETAVAILDRIVERMEMORY 0x00000001L
#define DDHAL_MISCCB32_UPDATENONLOCALHEAP   0x00000002L
#define DDHAL_MISCCB32_GETHEAPALIGNMENT     0x00000004L
#define DDHAL_MISCCB32_GETSYSMEMBLTSTATUS   0x00000008L

typedef struct _DDHAL_CREATESURFACEEXDATA *LPDDHAL_CREATESURFACEEXDATA;
typedef struct _DDHAL_GETDRIVERSTATEDATA *LPDDHAL_GETDRIVERSTATEDATA;
typedef struct _DDHAL_DESTROYDDLOCALDATA *LPDDHAL_DESTROYDDLOCALDATA;

typedef DWORD (DDI_CB *LPDDHAL_CREATESURFACEEX)(LPDDHAL_CREATESURFACEEXDATA);
typedef DWORD (DDI_CB *LPDDHAL_GETDRIVERSTATE)(LPDDHAL_GETDRIVERSTATEDATA);
typedef DWORD (DDI_CB *LPDDHAL_DESTROYDDLOCAL)(LPDDHAL_DESTROYDDLOCALDATA);

/* GUID_Miscellaneous2Callbacks reply (DX7+): surface handles for DP2. */
typedef struct _DDHAL_DDMISCELLANEOUS2CALLBACKS {
    DWORD                   dwSize;
    DWORD                   dwFlags;    /* DDHAL_MISC2CB32_* */
    LPVOID                  Reserved;   /* AlphaBlt slot, unused on 9x */
    LPDDHAL_CREATESURFACEEX CreateSurfaceEx;
    LPDDHAL_GETDRIVERSTATE  GetDriverState;
    LPDDHAL_DESTROYDDLOCAL  DestroyDDLocal;
} DDHAL_DDMISCELLANEOUS2CALLBACKS, *LPDDHAL_DDMISCELLANEOUS2CALLBACKS;

#define DDMISCELLANEOUS2CALLBACKSSIZE sizeof(DDHAL_DDMISCELLANEOUS2CALLBACKS)

#define DDHAL_MISC2CB32_ALPHABLT            0x00000001L
#define DDHAL_MISC2CB32_CREATESURFACEEX     0x00000002L
#define DDHAL_MISC2CB32_GETDRIVERSTATE      0x00000004L
#define DDHAL_MISC2CB32_DESTROYDDLOCAL      0x00000008L

/* ------------------------------------------------------------------ */
/* GetDriverInfo and DDHALINFO                                         */
/* ------------------------------------------------------------------ */

typedef struct _DDHAL_GETDRIVERINFODATA *LPDDHAL_GETDRIVERINFODATA;
typedef DWORD (DDI_CB *LPDDHAL_GETDRIVERINFO)(LPDDHAL_GETDRIVERINFODATA);

typedef struct _DDHAL_GETDRIVERINFODATA {
    DWORD     dwSize;
    DWORD     dwFlags;
    GUID      guidInfo;         /* what is asked for (GUID_* below) */
    DWORD     dwExpectedSize;   /* size of the buffer at lpvData */
    LPVOID    lpvData;          /* where the driver writes the answer */
    DWORD     dwActualSize;     /* out: bytes the driver would provide */
    HRESULT   ddRVal;
    ULONG_PTR dwContext;        /* value returned by the 32-bit init */
} DDHAL_GETDRIVERINFODATA;

/*
 * Handed to DDRAW16's DDHAL_SetInfo by the 16-bit display driver during
 * DDCREATEDRIVEROBJECT. All pointers are 4 bytes on both sides: the
 * callback tables are 16:16 pointers when the 16-bit driver fills them in,
 * the callbacks inside the tables are flat 32-bit HAL addresses.
 */
typedef struct _DDHALINFO {
    DWORD                      dwSize;
    LPDDHAL_DDCALLBACKS        lpDDCallbacks;
    LPDDHAL_DDSURFACECALLBACKS lpDDSurfaceCallbacks;
    LPDDHAL_DDPALETTECALLBACKS lpDDPaletteCallbacks;
    VIDMEMINFO                 vmiData;
    DDCORECAPS                 ddCaps;
    DWORD                      dwMonitorFrequency;
    LPDDHAL_GETDRIVERINFO      GetDriverInfo;
    DWORD                      dwModeIndex;
    LPDWORD                    lpdwFourCC;
    DWORD                      dwNumModes;
    LPDDHALMODEINFO            lpModeInfo;
    DWORD                      dwFlags;     /* DDHALINFO_* */
    LPVOID                     lpPDevice;   /* 16:16 PDEVICE of the driver */
    DWORD                      hInstance;   /* 16-bit driver instance */
    /* DirectX 2 */
    ULONG_PTR                  lpD3DGlobalDriverData; /* LPD3DHAL_GLOBALDRIVERDATA */
    ULONG_PTR                  lpD3DHALCallbacks;     /* LPD3DHAL_CALLBACKS */
    LPDDHAL_DDEXEBUFCALLBACKS  lpDDExeBufCallbacks;
} DDHALINFO;

#define DDHALINFOSIZE_V2 sizeof(DDHALINFO)

#define DDHALINFO_ISPRIMARYDISPLAY  0x00000001L
#define DDHALINFO_MODEXILLEGAL      0x00000002L
#define DDHALINFO_GETDRIVERINFOSET  0x00000004L
#define DDHALINFO_GETDRIVERINFO2    0x00000008L /* DX8: GetDriverInfo2 aware */

/* DDRAW16.DLL services, passed with DDNEWCALLBACKFNS. 16-bit far
 * functions on the 16-bit side; listed for the 32-bit view only. */
typedef BOOL    (DDAPI *LPDDHAL_SETINFO)(LPDDHALINFO lpDDHalInfo, BOOL reset);
typedef FLATPTR (DDAPI *LPDDHAL_VIDMEMALLOC)(LPDDRAWI_DIRECTDRAW_GBL lpDD,
                                             int heap, DWORD dwWidth,
                                             DWORD dwHeight);
typedef void    (DDAPI *LPDDHAL_VIDMEMFREE)(LPDDRAWI_DIRECTDRAW_GBL lpDD,
                                            int heap, FLATPTR fpMem);

typedef struct _DDHALDDRAWFNS {
    DWORD               dwSize;
    LPDDHAL_SETINFO     lpSetInfo;
    LPDDHAL_VIDMEMALLOC lpVidMemAlloc;
    LPDDHAL_VIDMEMFREE  lpVidMemFree;
} DDHALDDRAWFNS, *LPDDHALDDRAWFNS;

/* ------------------------------------------------------------------ */
/* Callback parameter blocks                                           */
/* The trailing function pointer in most of them is the runtime's      */
/* private copy of the callback; drivers must not rely on it.          */
/* ------------------------------------------------------------------ */

typedef struct _DDHAL_DESTROYDRIVERDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    HRESULT                 ddRVal;
    LPDDHAL_DESTROYDRIVER   DestroyDriver;
} DDHAL_DESTROYDRIVERDATA;

typedef struct _DDHAL_SETMODEDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DWORD                   dwModeIndex;
    HRESULT                 ddRVal;
    LPDDHAL_SETMODE         SetMode;
    BOOL                    inexcl;
    BOOL                    useRefreshRate;
} DDHAL_SETMODEDATA;

typedef struct _DDHAL_CREATESURFACEDATA {
    LPDDRAWI_DIRECTDRAW_GBL    lpDD;
    LPDDSURFACEDESC            lpDDSurfaceDesc; /* really a DDSURFACEDESC2 on DX6+ */
    LPDDRAWI_DDRAWSURFACE_LCL *lplpSList;
    DWORD                      dwSCnt;
    HRESULT                    ddRVal;
    LPDDHAL_CREATESURFACE      CreateSurface;
} DDHAL_CREATESURFACEDATA;

typedef struct _DDHAL_CANCREATESURFACEDATA {
    LPDDRAWI_DIRECTDRAW_GBL  lpDD;
    LPDDSURFACEDESC          lpDDSurfaceDesc;
    DWORD                    bIsDifferentPixelFormat;
    HRESULT                  ddRVal;
    LPDDHAL_CANCREATESURFACE CanCreateSurface;
} DDHAL_CANCREATESURFACEDATA;

typedef struct _DDHAL_CREATEPALETTEDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWPALETTE_GBL lpDDPalette;
    LPPALETTEENTRY            lpColorTable;
    HRESULT                   ddRVal;
    LPDDHAL_CREATEPALETTE     CreatePalette;
    BOOL                      is_excl;
} DDHAL_CREATEPALETTEDATA;

typedef struct _DDHAL_SETEXCLUSIVEMODEDATA {
    LPDDRAWI_DIRECTDRAW_GBL  lpDD;
    DWORD                    dwEnterExcl;
    DWORD                    dwReserved;
    HRESULT                  ddRVal;
    LPDDHAL_SETEXCLUSIVEMODE SetExclusiveMode;
} DDHAL_SETEXCLUSIVEMODEDATA;

typedef struct _DDHAL_FLIPTOGDISURFACEDATA {
    LPDDRAWI_DIRECTDRAW_GBL  lpDD;
    DWORD                    dwToGDI;
    DWORD                    dwReserved;
    HRESULT                  ddRVal;
    LPDDHAL_FLIPTOGDISURFACE FlipToGDISurface;
} DDHAL_FLIPTOGDISURFACEDATA;

typedef struct _DDHAL_GETSCANLINEDATA {
    LPDDRAWI_DIRECTDRAW_GBL lpDD;
    DWORD                   dwScanLine;
    HRESULT                 ddRVal;
    LPDDHAL_GETSCANLINE     GetScanLine;
} DDHAL_GETSCANLINEDATA;

typedef struct _DDHAL_WAITFORVERTICALBLANKDATA {
    LPDDRAWI_DIRECTDRAW_GBL      lpDD;
    DWORD                        dwFlags;   /* DDWAITVB_* */
    DWORD                        bIsInVB;
    ULONG_PTR                    hEvent;
    HRESULT                      ddRVal;
    LPDDHAL_WAITFORVERTICALBLANK WaitForVerticalBlank;
} DDHAL_WAITFORVERTICALBLANKDATA;

/* SetColorKey on the DirectDraw object (driver-level colour key). */
typedef struct _DDHAL_DRVSETCOLORKEYDATA {
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    DWORD                     dwFlags;
    DDCOLORKEY                ckNew;
    HRESULT                   ddRVal;
    LPDDHAL_SETCOLORKEY       SetColorKey;
} DDHAL_DRVSETCOLORKEYDATA;

typedef struct _DDHAL_DESTROYSURFACEDATA {
    LPDDRAWI_DIRECTDRAW_GBL      lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL    lpDDSurface;
    HRESULT                      ddRVal;
    LPDDHALSURFCB_DESTROYSURFACE DestroySurface;
} DDHAL_DESTROYSURFACEDATA;

typedef struct _DDHAL_FLIPDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpSurfCurr;
    LPDDRAWI_DDRAWSURFACE_LCL lpSurfTarg;
    DWORD                     dwFlags;      /* DDFLIP_* */
    HRESULT                   ddRVal;
    LPDDHALSURFCB_FLIP        Flip;
    /* DirectX 7: stereo left buffers */
    LPDDRAWI_DDRAWSURFACE_LCL lpSurfCurrLeft;
    LPDDRAWI_DDRAWSURFACE_LCL lpSurfTargLeft;
} DDHAL_FLIPDATA;

typedef struct _DDHAL_SETCLIPLISTDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    HRESULT                   ddRVal;
    LPDDHALSURFCB_SETCLIPLIST SetClipList;
} DDHAL_SETCLIPLISTDATA;

typedef struct _DDHAL_LOCKDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    DWORD                     bHasRect;
    RECTL                     rArea;
    LPVOID                    lpSurfData;   /* out: pointer to the data */
    HRESULT                   ddRVal;
    LPDDHALSURFCB_LOCK        Lock;
    DWORD                     dwFlags;      /* DDLOCK_* */
} DDHAL_LOCKDATA;

typedef struct _DDHAL_UNLOCKDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    HRESULT                   ddRVal;
    LPDDHALSURFCB_UNLOCK      Unlock;
} DDHAL_UNLOCKDATA;

typedef struct _DDHAL_BLTDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDDestSurface;
    RECTL                     rDest;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSrcSurface;
    RECTL                     rSrc;
    DWORD                     dwFlags;      /* DDBLT_* */
    DWORD                     dwROPFlags;   /* ROP_HAS_* */
    DDBLTFX                   bltFX;
    HRESULT                   ddRVal;
    LPDDHALSURFCB_BLT         Blt;
    BOOL                      IsClipped;
    RECTL                     rOrigDest;
    RECTL                     rOrigSrc;
    DWORD                     dwRectCnt;
    LPRECT                    prDestRects;
} DDHAL_BLTDATA;

#define ROP_HAS_SOURCE              0x00000001L
#define ROP_HAS_PATTERN             0x00000002L
#define ROP_HAS_SOURCEPATTERN       (ROP_HAS_SOURCE | ROP_HAS_PATTERN)

typedef struct _DDHAL_SETCOLORKEYDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    DWORD                     dwFlags;      /* DDCKEY_* */
    DDCOLORKEY                ckNew;
    HRESULT                   ddRVal;
    LPDDHALSURFCB_SETCOLORKEY SetColorKey;
} DDHAL_SETCOLORKEYDATA;

typedef struct _DDHAL_ADDATTACHEDSURFACEDATA {
    LPDDRAWI_DIRECTDRAW_GBL          lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL        lpDDSurface;
    LPDDRAWI_DDRAWSURFACE_LCL        lpSurfAttached;
    HRESULT                          ddRVal;
    LPDDHALSURFCB_ADDATTACHEDSURFACE AddAttachedSurface;
} DDHAL_ADDATTACHEDSURFACEDATA;

typedef struct _DDHAL_GETBLTSTATUSDATA {
    LPDDRAWI_DIRECTDRAW_GBL    lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL  lpDDSurface;
    DWORD                      dwFlags;     /* DDGBS_* */
    HRESULT                    ddRVal;
    LPDDHALSURFCB_GETBLTSTATUS GetBltStatus;
} DDHAL_GETBLTSTATUSDATA;

typedef struct _DDHAL_GETFLIPSTATUSDATA {
    LPDDRAWI_DIRECTDRAW_GBL     lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL   lpDDSurface;
    DWORD                       dwFlags;    /* DDGFS_* */
    HRESULT                     ddRVal;
    LPDDHALSURFCB_GETFLIPSTATUS GetFlipStatus;
} DDHAL_GETFLIPSTATUSDATA;

typedef struct _DDHAL_UPDATEOVERLAYDATA {
    LPDDRAWI_DIRECTDRAW_GBL     lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL   lpDDDestSurface;
    RECTL                       rDest;
    LPDDRAWI_DDRAWSURFACE_LCL   lpDDSrcSurface;
    RECTL                       rSrc;
    DWORD                       dwFlags;    /* DDOVER_* */
    DDOVERLAYFX                 overlayFX;
    HRESULT                     ddRVal;
    LPDDHALSURFCB_UPDATEOVERLAY UpdateOverlay;
} DDHAL_UPDATEOVERLAYDATA;

typedef struct _DDHAL_SETOVERLAYPOSITIONDATA {
    LPDDRAWI_DIRECTDRAW_GBL          lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL        lpDDSrcSurface;
    LPDDRAWI_DDRAWSURFACE_LCL        lpDDDestSurface;
    LONG                             lXPos;
    LONG                             lYPos;
    HRESULT                          ddRVal;
    LPDDHALSURFCB_SETOVERLAYPOSITION SetOverlayPosition;
} DDHAL_SETOVERLAYPOSITIONDATA;

typedef struct _DDHAL_SETPALETTEDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
    LPDDRAWI_DDRAWPALETTE_GBL lpDDPalette;
    HRESULT                   ddRVal;
    LPDDHALSURFCB_SETPALETTE  SetPalette;
    BOOL                      Attach;
} DDHAL_SETPALETTEDATA;

typedef struct _DDHAL_DESTROYPALETTEDATA {
    LPDDRAWI_DIRECTDRAW_GBL     lpDD;
    LPDDRAWI_DDRAWPALETTE_GBL   lpDDPalette;
    HRESULT                     ddRVal;
    LPDDHALPALCB_DESTROYPALETTE DestroyPalette;
} DDHAL_DESTROYPALETTEDATA;

typedef struct _DDHAL_SETENTRIESDATA {
    LPDDRAWI_DIRECTDRAW_GBL   lpDD;
    LPDDRAWI_DDRAWPALETTE_GBL lpDDPalette;
    DWORD                     dwBase;
    DWORD                     dwNumEntries;
    LPPALETTEENTRY            lpEntries;
    HRESULT                   ddRVal;
    LPDDHALPALCB_SETENTRIES   SetEntries;
} DDHAL_SETENTRIESDATA;

typedef struct _DDHAL_GETAVAILDRIVERMEMORYDATA {
    LPDDRAWI_DIRECTDRAW_GBL      lpDD;
    DDSCAPS                      DDSCaps;
    DWORD                        dwTotal;
    DWORD                        dwFree;
    HRESULT                      ddRVal;
    LPDDHAL_GETAVAILDRIVERMEMORY GetAvailDriverMemory;
    /* DirectX 6: only present if the runtime said so via DDVERSIONINFO */
    DDSCAPSEX                    ddsCapsEx;
} DDHAL_GETAVAILDRIVERMEMORYDATA;

typedef struct _DDHAL_UPDATENONLOCALHEAPDATA {
    LPDDRAWI_DIRECTDRAW_GBL    lpDD;
    DWORD                      dwHeap;
    FLATPTR                    fpGARTLin;
    FLATPTR                    fpGARTDev;
    ULONG_PTR                  ulPolicyMaxBytes;
    HRESULT                    ddRVal;
    LPDDHAL_UPDATENONLOCALHEAP UpdateNonLocalHeap;
} DDHAL_UPDATENONLOCALHEAPDATA;

typedef struct _DDHAL_GETHEAPALIGNMENTDATA {
    ULONG_PTR                dwInstance;    /* 32-bit init's return value */
    DWORD                    dwHeap;
    HRESULT                  ddRVal;
    LPDDHAL_GETHEAPALIGNMENT GetHeapAlignment;
    HEAPALIGNMENT            Alignment;     /* out */
} DDHAL_GETHEAPALIGNMENTDATA;

/* CreateSurfaceEx: associates lpDDSLcl->lpSurfMore->dwSurfaceHandle (the
 * handle used in DP2 tokens) with the surface, for all attached surfaces. */
typedef struct _DDHAL_CREATESURFACEEXDATA {
    DWORD                     dwFlags;      /* always 0 */
    LPDDRAWI_DIRECTDRAW_LCL   lpDDLcl;
    LPDDRAWI_DDRAWSURFACE_LCL lpDDSLcl;
    HRESULT                   ddRVal;
} DDHAL_CREATESURFACEEXDATA;

typedef struct _DDHAL_GETDRIVERSTATEDATA {
    DWORD     dwFlags;      /* D3DDEVINFOID_* / driver-defined */
    DDI_ANON union {
        ULONG_PTR dwhContext;   /* D3D context handle */
    };
    LPDWORD   lpdwStates;
    DWORD     dwLength;
    HRESULT   ddRVal;
} DDHAL_GETDRIVERSTATEDATA;

typedef struct _DDHAL_DESTROYDDLOCALDATA {
    DWORD                   dwFlags;
    LPDDRAWI_DIRECTDRAW_LCL pDDLcl;
    HRESULT                 ddRVal;
} DDHAL_DESTROYDDLOCALDATA;

/* ------------------------------------------------------------------ */
/* Runtime objects                                                     */
/* ------------------------------------------------------------------ */

typedef HRESULT (WINAPI *LPDDGAMMACALIBRATORPROC)(LPDDGAMMARAMP, LPBYTE);

typedef struct _IUNKNOWN_LIST {
    struct _IUNKNOWN_LIST *lpLink;
    LPGUID                 lpGuid;
    LPVOID                 lpIUnknown;  /* IUnknown * */
} IUNKNOWN_LIST, *LPIUNKNOWN_LIST;

typedef struct _PROCESS_LIST {
    struct _PROCESS_LIST *lpLink;
    DWORD                 dwProcessId;
    DWORD                 dwRefCnt;
    DWORD                 dwAlphaDepth;
    DWORD                 dwZDepth;
} PROCESS_LIST, *LPPROCESS_LIST;

typedef struct _ATTACHLIST {
    DWORD                     dwFlags;  /* DDAL_* */
    struct _ATTACHLIST       *lpLink;
    LPDDRAWI_DDRAWSURFACE_LCL lpAttached;
    LPDDRAWI_DDRAWSURFACE_INT lpIAttached;
} ATTACHLIST, *LPATTACHLIST;

#define DDAL_IMPLICIT               0x00000001L

typedef struct _ACCESSRECTLIST {
    struct _ACCESSRECTLIST *lpLink;
    RECT                    rDest;
    LPDDRAWI_DIRECTDRAW_LCL lpOwner;
    LPVOID                  lpSurfaceData;
    DWORD                   dwFlags;
    LPHEAPALIASINFO         lpHeapAliasInfo;
} ACCESSRECTLIST, *LPACCESSRECTLIST;

typedef struct _DBLNODE {
    struct _DBLNODE          *next;
    struct _DBLNODE          *prev;
    LPDDRAWI_DDRAWSURFACE_LCL object;
    LPDDRAWI_DDRAWSURFACE_INT object_int;
} DBLNODE, *LPDBLNODE;

/* --- DirectDraw object --- */

typedef struct _DDRAWI_DIRECTDRAW_INT {
    LPVOID                  lpVtbl;
    LPDDRAWI_DIRECTDRAW_LCL lpLcl;
    LPDDRAWI_DIRECTDRAW_INT lpLink;
    DWORD                   dwIntRefCnt;
} DDRAWI_DIRECTDRAW_INT;

typedef struct _DDRAWI_DIRECTDRAW_LCL {
    DWORD                     lpDDMore;
    LPDDRAWI_DIRECTDRAW_GBL   lpGbl;
    DWORD                     dwUnused0;
    DWORD                     dwLocalFlags;     /* DDRAWILCL_* */
    DWORD                     dwLocalRefCnt;
    DWORD                     dwProcessId;
    LPVOID                    pUnkOuter;        /* IUnknown * */
    DWORD                     dwObsolete1;
    ULONG_PTR                 hWnd;
    ULONG_PTR                 hDC;
    DWORD                     dwErrorMode;
    LPDDRAWI_DDRAWSURFACE_INT lpPrimary;
    LPDDRAWI_DDRAWSURFACE_INT lpCB;
    DWORD                     dwPreferredMode;
    /* DirectX 2 */
    HINSTANCE                 hD3DInstance;
    LPVOID                    pD3DIUnknown;     /* IUnknown * */
    LPDDHAL_CALLBACKS         lpDDCB;
    ULONG_PTR                 hDDVxd;
    /* DirectX 5 */
    DWORD                     dwAppHackFlags;
    /* DirectX 5A */
    ULONG_PTR                 hFocusWnd;
    DWORD                     dwHotTracking;
    DWORD                     dwIMEState;
    /* DirectX 6 */
    ULONG_PTR                 hWndPopup;
    ULONG_PTR                 hDD;
    ULONG_PTR                 hGammaCalibrator;
    LPDDGAMMACALIBRATORPROC   lpGammaCalibrator;
} DDRAWI_DIRECTDRAW_LCL;

#define DDRAWILCL_HASEXCLUSIVEMODE      0x00000001L
#define DDRAWILCL_ISFULLSCREEN          0x00000002L
#define DDRAWILCL_SETCOOPCALLED         0x00000004L
#define DDRAWILCL_ACTIVEYES             0x00000008L
#define DDRAWILCL_ACTIVENO              0x00000010L
#define DDRAWILCL_HOOKEDHWND            0x00000020L
#define DDRAWILCL_ALLOWMODEX            0x00000040L
#define DDRAWILCL_V1SCLBEHAVIOUR        0x00000080L
#define DDRAWILCL_MODEHASBEENCHANGED    0x00000100L
#define DDRAWILCL_CREATEDWINDOW         0x00000200L
#define DDRAWILCL_DIRTYDC               0x00000400L
#define DDRAWILCL_DISABLEINACTIVATE     0x00000800L
#define DDRAWILCL_CURSORCLIPPED         0x00001000L
#define DDRAWILCL_EXPLICITMONITOR       0x00002000L
#define DDRAWILCL_MULTITHREADED         0x00004000L
#define DDRAWILCL_FPUSETUP              0x00008000L
#define DDRAWILCL_POWEREDDOWN           0x00010000L
#define DDRAWILCL_DIRECTDRAW7           0x00020000L
#define DDRAWILCL_ATTEMPTEDD3DCONTEXT   0x00040000L
#define DDRAWILCL_FPUPRESERVE           0x00080000L
#define DDRAWILCL_DX8DRIVER             0x00100000L
#define DDRAWILCL_DIRECTDRAW8           0x00200000L

typedef struct _DDRAWI_DIRECTDRAW_GBL {
    DWORD                     dwRefCnt;
    DWORD                     dwFlags;          /* DDRAWI_* */
    FLATPTR                   fpPrimaryOrig;
    DDCORECAPS                ddCaps;
    DWORD                     dwInternal1;
    DWORD                     dwUnused1[9];
    LPDDHAL_CALLBACKS         lpDDCBtmp;
    LPDDRAWI_DDRAWSURFACE_INT dsList;
    LPDDRAWI_DDRAWPALETTE_INT palList;
    LPDDRAWI_DDRAWCLIPPER_INT clipperList;
    LPDDRAWI_DIRECTDRAW_GBL   lp16DD;           /* 16:16 alias of this */
    DWORD                     dwMaxOverlays;
    DWORD                     dwCurrOverlays;
    DWORD                     dwMonitorFrequency;
    DDCORECAPS                ddHELCaps;
    DWORD                     dwUnused2[50];
    DDCOLORKEY                ddckCKDestOverlay;
    DDCOLORKEY                ddckCKSrcOverlay;
    VIDMEMINFO                vmiData;
    LPVOID                    lpDriverHandle;
    LPDDRAWI_DIRECTDRAW_LCL   lpExclusiveOwner;
    DWORD                     dwModeIndex;
    DWORD                     dwModeIndexOrig;
    DWORD                     dwNumFourCC;
    LPDWORD                   lpdwFourCC;
    DWORD                     dwNumModes;
    LPDDHALMODEINFO           lpModeInfo;
    PROCESS_LIST              plProcessList;
    DWORD                     dwSurfaceLockCount;
    DWORD                     dwAliasedLockCnt;
    ULONG_PTR                 dwReserved3;      /* for the display driver */
    ULONG_PTR                 hDD;
    char                      cObsolete[12];
    DWORD                     dwReserved1;      /* for the display driver */
    DWORD                     dwReserved2;      /* for the display driver */
    DBLNODE                   dbnOverlayRoot;
    volatile LPWORD           lpwPDeviceFlags;
    DWORD                     dwPDevice;        /* 16:16 PDEVICE */
    DWORD                     dwWin16LockCnt;
    DWORD                     dwUnused3;        /* DX5: lpWin16LockOwner */
    DWORD                     hInstance;
    DWORD                     dwEvent16;
    DWORD                     dwSaveNumModes;
    /* DirectX 2 */
    ULONG_PTR                 lpD3DGlobalDriverData;
    ULONG_PTR                 lpD3DHALCallbacks;
    DDCORECAPS                ddBothCaps;
    /* DirectX 5 */
    LPDDVIDEOPORTCAPS         lpDDVideoPortCaps;
    LPDDRAWI_DDVIDEOPORT_INT  dvpList;
    ULONG_PTR                 lpD3DHALCallbacks2;
    RECT                      rectDevice;
    DWORD                     cMonitors;
    LPVOID                    gpbmiSrc;
    LPVOID                    gpbmiDest;
    LPHEAPALIASINFO           phaiHeapAliases;
    ULONG_PTR                 hKernelHandle;
    ULONG_PTR                 pfnNotifyProc;
    LPDDKERNELCAPS            lpDDKernelCaps;
    LPDDNONLOCALVIDMEMCAPS    lpddNLVCaps;
    LPDDNONLOCALVIDMEMCAPS    lpddNLVHELCaps;
    LPDDNONLOCALVIDMEMCAPS    lpddNLVBothCaps;
    ULONG_PTR                 lpD3DExtendedCaps;
    /* DirectX 5A */
    DWORD                     dwDOSBoxEvent;
    RECT                      rectDesktop;
    char                      cDriverName[MAX_DRIVER_NAME];
    /* DirectX 6 */
    ULONG_PTR                 lpD3DHALCallbacks3;
    DWORD                     dwNumZPixelFormats;
    LPDDPIXELFORMAT           lpZPixelFormats;
    LPDDRAWI_DDMOTIONCOMP_INT mcList;
    DWORD                     hDDVxd;
    DDSCAPSEX                 ddsCapsMore;
} DDRAWI_DIRECTDRAW_GBL;

#define DDRAWI_xxxxxxxxx1               0x00000001L
#define DDRAWI_xxxxxxxxx2               0x00000002L
#define DDRAWI_VIRTUALDESKTOP           0x00000008L
#define DDRAWI_MODEX                    0x00000010L
#define DDRAWI_DISPLAYDRV               0x00000020L
#define DDRAWI_FULLSCREEN               0x00000040L
#define DDRAWI_MODECHANGED              0x00000080L
#define DDRAWI_NOHARDWARE               0x00000100L
#define DDRAWI_PALETTEINIT              0x00000200L
#define DDRAWI_NOEMULATION              0x00000400L
#define DDRAWI_HASCKEYDESTOVERLAY       0x00000800L
#define DDRAWI_HASCKEYSRCOVERLAY        0x00001000L
#define DDRAWI_HASGDIPALETTE            0x00002000L
#define DDRAWI_EMULATIONINITIALIZED     0x00004000L
#define DDRAWI_HASGDIPALETTE_EXCLUSIVE  0x00008000L
#define DDRAWI_MODEXILLEGAL             0x00010000L
#define DDRAWI_FLIPPEDTOGDI             0x00020000L
#define DDRAWI_NEEDSWIN16FORVRAMLOCK    0x00040000L
#define DDRAWI_PDEVICEVRAMBITCLEARED    0x00080000L
#define DDRAWI_STANDARDVGA              0x00100000L
#define DDRAWI_EXTENDEDALIGNMENT        0x00200000L
#define DDRAWI_CHANGINGMODE             0x00400000L
#define DDRAWI_GDIDRV                   0x00800000L
#define DDRAWI_ATTACHEDTODESKTOP        0x01000000L
#define DDRAWI_UMODELOADED              0x02000000L
#define DDRAWI_DDRAWDATANOTFETCHED      0x04000000L
#define DDRAWI_SECONDARYDRIVERLOADED    0x08000000L
#define DDRAWI_TESTINGMODES             0x10000000L
#define DDRAWI_DRIVERINFO2              0x20000000L
#define DDRAWI_BADPDEV                  0x40000000L

/* --- Surface objects --- */

typedef struct _DDRAWI_DDRAWSURFACE_INT {
    LPVOID                    lpVtbl;
    LPDDRAWI_DDRAWSURFACE_LCL lpLcl;
    LPDDRAWI_DDRAWSURFACE_INT lpLink;
    DWORD                     dwIntRefCnt;
} DDRAWI_DDRAWSURFACE_INT;

typedef struct _DDRAWI_DDRAWSURFACE_GBL {
    DWORD   dwRefCnt;
    DWORD   dwGlobalFlags;      /* DDRAWISURFGBL_* */
    DDI_ANON union {
        LPACCESSRECTLIST lpRectList;
        DWORD            dwBlockSizeY;  /* DDHAL_PLEASEALLOC_BLOCKSIZE */
        LONG             lSlicePitch;   /* volume textures (DX8) */
    };
    DDI_ANON union {
        LPVMEMHEAP lpVidMemHeap;
        DWORD      dwBlockSizeX;        /* DDHAL_PLEASEALLOC_BLOCKSIZE */
    };
    DDI_ANON union {
        LPDDRAWI_DIRECTDRAW_GBL lpDD;
        LPVOID                  lpDDHandle;
    };
    FLATPTR fpVidMem;           /* linear address of the surface data */
    DDI_ANON union {
        LONG  lPitch;
        DWORD dwLinearSize;     /* DDHAL_PLEASEALLOC_LINEARSIZE, buffers */
    };
    WORD    wHeight;
    WORD    wWidth;
    DWORD   dwUsageCount;
    ULONG_PTR dwReserved1;      /* for the display driver */
    DDPIXELFORMAT ddpfSurface;  /* valid if DDRAWISURF_HASPIXELFORMAT */
} DDRAWI_DDRAWSURFACE_GBL;

#define DDRAWISURFGBL_MEMFREE                   0x00000001L
#define DDRAWISURFGBL_SYSMEMREQUESTED           0x00000002L
#define DDRAWISURFGBL_ISGDISURFACE              0x00000004L
#define DDRAWISURFGBL_SOFTWAREAUTOFLIP          0x00000008L
#define DDRAWISURFGBL_LOCKNOTHOLDINGWIN16LOCK   0x00000010L
#define DDRAWISURFGBL_LOCKVRAMSTYLE             0x00000020L
#define DDRAWISURFGBL_LOCKBROKEN                0x00000040L
#define DDRAWISURFGBL_IMPLICITHANDLE            0x00000080L
#define DDRAWISURFGBL_ISCLIENTMEM               0x00000100L
#define DDRAWISURFGBL_HARDWAREOPSOURCE          0x00000200L
#define DDRAWISURFGBL_HARDWAREOPDEST            0x00000400L
#define DDRAWISURFGBL_HARDWAREOPSTARTED \
    (DDRAWISURFGBL_HARDWAREOPSOURCE | DDRAWISURFGBL_HARDWAREOPDEST)
#define DDRAWISURFGBL_VPORTINTERLEAVED          0x00000800L
#define DDRAWISURFGBL_VPORTDATA                 0x00001000L
#define DDRAWISURFGBL_LATEALLOCATELINEAR        0x00002000L
#define DDRAWISURFGBL_SYSMEMEXECUTEBUFFER       0x00004000L
#define DDRAWISURFGBL_FASTLOCKHELD              0x00008000L
#define DDRAWISURFGBL_READONLYLOCKHELD          0x00010000L
#define DDRAWISURFGBL_DX8SURFACE                0x00080000L
#define DDRAWISURFGBL_DDHELDONTFREE             0x00100000L
#define DDRAWISURFGBL_NOTIFYWHENUNLOCKED        0x00200000L
#define DDRAWISURFGBL_RESERVED0                 0x80000000L

/* Lives immediately *before* DDRAWI_DDRAWSURFACE_GBL in memory: the runtime
 * stores a pointer to it in the DWORD preceding the GBL structure. */
typedef struct _DDRAWI_DDRAWSURFACE_GBL_MORE {
    DWORD            dwSize;
    DDI_ANON union {
        DWORD   dwPhysicalPageTable;
        FLATPTR fpPhysicalVidMem;   /* physical address, if known */
    };
    LPDWORD          pPageTable;
    DWORD            cPages;
    ULONG_PTR        dwSavedDCContext;
    FLATPTR          fpAliasedVidMem;
    ULONG_PTR        dwDriverReserved;  /* for the display driver */
    ULONG_PTR        dwHELReserved;
    DWORD            cPageUnlocks;
    ULONG_PTR        hKernelSurface;
    DWORD            dwKernelRefCnt;
    LPDDCOLORCONTROL lpColorInfo;
    FLATPTR          fpNTAlias;
    DWORD            dwContentsStamp;
    LPVOID           lpvUnswappedDriverReserved;
    LPVOID           lpDDRAWReserved2;
    DWORD            dwDDRAWReserved1;
    DWORD            dwDDRAWReserved2;
    FLATPTR          fpAliasOfVidMem;
} DDRAWI_DDRAWSURFACE_GBL_MORE;

#define GET_LPDDRAWSURFACE_GBL_MORE(gbl) \
    (((LPDDRAWI_DDRAWSURFACE_GBL_MORE *)(void *)(gbl))[-1])
#define SURFACE_PHYSICALVIDMEM(gbl) \
    (GET_LPDDRAWSURFACE_GBL_MORE(gbl)->fpPhysicalVidMem)

typedef struct _DDRAWI_DDRAWSURFACE_MORE {
    DWORD                     dwSize;
    IUNKNOWN_LIST            *lpIUnknowns;
    LPDDRAWI_DIRECTDRAW_LCL   lpDD_lcl;
    DWORD                     dwPageLockCount;
    DWORD                     dwBytesAllocated;
    LPDDRAWI_DIRECTDRAW_INT   lpDD_int;
    DWORD                     dwMipMapCount;
    LPDDRAWI_DDRAWCLIPPER_INT lpDDIClipper;
    /* DirectX 5 */
    LPHEAPALIASINFO           lpHeapAliasInfo;
    DWORD                     dwOverlayFlags;
    VOID                     *rgjunc;
    LPDDRAWI_DDVIDEOPORT_LCL  lpVideoPort;
    LPDDOVERLAYFX             lpddOverlayFX;
    DDSCAPSEX                 ddsCapsEx;        /* caps2/caps3/caps4 */
    DWORD                     dwTextureStage;
    LPVOID                    lpDDRAWReserved;
    LPVOID                    lpDDRAWReserved2;
    LPVOID                    lpDDrawReserved3;
    DWORD                     dwDDrawReserved4;
    LPVOID                    lpDDrawReserved5;
    LPDWORD                   lpGammaRamp;
    LPDWORD                   lpOriginalGammaRamp;
    LPVOID                    lpDDrawReserved6;
    /* (NT only: DISPLAYMODEINFO dmiDDrawReserved7 sits here) */
    DWORD                     dwSurfaceHandle;  /* DP2 handle (CreateSurfaceEx) */
    DWORD                     qwDDrawReserved8[2];
    LPVOID                    lpDDrawReserved9;
    DWORD                     cSurfaces;
    LPDDSURFACEDESC2          pCreatedDDSurfaceDesc2;
    LPDDRAWI_DDRAWSURFACE_LCL *slist;
    DWORD                     dwFVF;            /* vertex buffers */
    LPVOID                    lpVB;
} DDRAWI_DDRAWSURFACE_MORE;

typedef struct _DDRAWI_DDRAWSURFACE_LCL {
    LPDDRAWI_DDRAWSURFACE_MORE lpSurfMore;
    LPDDRAWI_DDRAWSURFACE_GBL  lpGbl;
    ULONG_PTR                  hDDSurface;
    LPATTACHLIST               lpAttachList;
    LPATTACHLIST               lpAttachListFrom;
    DWORD                      dwLocalRefCnt;
    DWORD                      dwProcessId;
    DWORD                      dwFlags;         /* DDRAWISURF_* */
    DDSCAPS                    ddsCaps;
    DDI_ANON union {
        LPDDRAWI_DDRAWPALETTE_INT lpDDPalette;
        LPDDRAWI_DDRAWPALETTE_INT lp16DDPalette;
    };
    DDI_ANON union {
        LPDDRAWI_DDRAWCLIPPER_LCL lpDDClipper;
        LPDDRAWI_DDRAWCLIPPER_INT lp16DDClipper;
    };
    DWORD                      dwModeCreatedIn;
    DWORD                      dwBackBufferCount;
    DDCOLORKEY                 ddckCKDestBlt;
    DDCOLORKEY                 ddckCKSrcBlt;
    ULONG_PTR                  hDC;
    ULONG_PTR                  dwReserved1;     /* for the display driver */
    DDCOLORKEY                 ddckCKSrcOverlay;
    DDCOLORKEY                 ddckCKDestOverlay;
    LPDDRAWI_DDRAWSURFACE_INT  lpSurfaceOverlaying;
    DBLNODE                    dbnOverlayNode;
    RECT                       rcOverlaySrc;
    RECT                       rcOverlayDest;
    DWORD                      dwClrXparent;
    DWORD                      dwAlpha;
    LONG                       lOverlayX;
    LONG                       lOverlayY;
} DDRAWI_DDRAWSURFACE_LCL;

#define DDRAWISURF_ATTACHED             0x00000001L
#define DDRAWISURF_IMPLICITCREATE       0x00000002L
#define DDRAWISURF_ISFREE               0x00000004L
#define DDRAWISURF_ATTACHED_FROM        0x00000008L
#define DDRAWISURF_IMPLICITROOT         0x00000010L
#define DDRAWISURF_PARTOFPRIMARYCHAIN   0x00000020L
#define DDRAWISURF_DATAISALIASED        0x00000040L
#define DDRAWISURF_HASDC                0x00000080L
#define DDRAWISURF_HASCKEYDESTOVERLAY   0x00000100L
#define DDRAWISURF_HASCKEYDESTBLT       0x00000200L
#define DDRAWISURF_HASCKEYSRCOVERLAY    0x00000400L
#define DDRAWISURF_HASCKEYSRCBLT        0x00000800L
#define DDRAWISURF_LOCKEXCLUDEDCURSOR   0x00001000L
#define DDRAWISURF_HASPIXELFORMAT       0x00002000L
#define DDRAWISURF_HASOVERLAYDATA       0x00004000L
#define DDRAWISURF_SETGAMMA             0x00008000L
#define DDRAWISURF_SW_CKEYDESTOVERLAY   0x00010000L
#define DDRAWISURF_SW_CKEYDESTBLT       0x00020000L
#define DDRAWISURF_SW_CKEYSRCOVERLAY    0x00040000L
#define DDRAWISURF_SW_CKEYSRCBLT        0x00080000L
#define DDRAWISURF_HW_CKEYDESTOVERLAY   0x00100000L
#define DDRAWISURF_HW_CKEYDESTBLT       0x00200000L
#define DDRAWISURF_HW_CKEYSRCOVERLAY    0x00400000L
#define DDRAWISURF_HW_CKEYSRCBLT        0x00800000L
#define DDRAWISURF_INMASTERSPRITELIST   0x01000000L
#define DDRAWISURF_HELCB                0x02000000L
#define DDRAWISURF_FRONTBUFFER          0x04000000L
#define DDRAWISURF_BACKBUFFER           0x08000000L
#define DDRAWISURF_INVALID              0x10000000L
#define DDRAWISURF_DCIBUSY              0x20000000L
#define DDRAWISURF_GETDCNULL            0x40000000L
#define DDRAWISURF_STEREOSURFACELEFT    0x20000000L /* DX7, reuses DCIBUSY */
#define DDRAWISURF_DRIVERMANAGED        0x40000000L /* DX7, reuses GETDCNULL */
#define DDRAWISURF_DCILOCK              0x80000000L

/* --- Palette objects --- */

typedef struct _DDRAWI_DDRAWPALETTE_INT {
    LPVOID                    lpVtbl;
    LPDDRAWI_DDRAWPALETTE_LCL lpLcl;
    LPDDRAWI_DDRAWPALETTE_INT lpLink;
    DWORD                     dwIntRefCnt;
} DDRAWI_DDRAWPALETTE_INT;

typedef struct _DDRAWI_DDRAWPALETTE_GBL {
    DWORD                   dwRefCnt;
    DWORD                   dwFlags;        /* DDRAWIPAL_* */
    LPDDRAWI_DIRECTDRAW_LCL lpDD_lcl;
    DWORD                   dwProcessId;
    LPPALETTEENTRY          lpColorTable;
    DDI_ANON union {
        ULONG_PTR dwReserved1;      /* for the display driver */
        HPALETTE  hHELGDIPalette;
    };
    DWORD                   dwDriverReserved;
    DWORD                   dwContentsStamp;
    DWORD                   dwSaveStamp;
    DWORD                   dwHandle;       /* DP2 palette handle (DX7) */
} DDRAWI_DDRAWPALETTE_GBL;

#define DDRAWIPAL_256           0x00000001L
#define DDRAWIPAL_16            0x00000002L
#define DDRAWIPAL_GDI           0x00000004L
#define DDRAWIPAL_STORED_8      0x00000008L
#define DDRAWIPAL_STORED_16     0x00000010L
#define DDRAWIPAL_STORED_24     0x00000020L
#define DDRAWIPAL_EXCLUSIVE     0x00000040L
#define DDRAWIPAL_INHEL         0x00000080L
#define DDRAWIPAL_DIRTY         0x00000100L
#define DDRAWIPAL_ALLOW256      0x00000200L
#define DDRAWIPAL_4             0x00000400L
#define DDRAWIPAL_2             0x00000800L
#define DDRAWIPAL_STORED_8INDEX 0x00001000L
#define DDRAWIPAL_ALPHA         0x00002000L

typedef struct _DDRAWI_DDRAWPALETTE_LCL {
    DWORD                     lpPalMore;
    LPDDRAWI_DDRAWPALETTE_GBL lpGbl;
    ULONG_PTR                 dwUnused0;
    DWORD                     dwLocalRefCnt;
    LPVOID                    pUnkOuter;    /* IUnknown * */
    LPDDRAWI_DIRECTDRAW_LCL   lpDD_lcl;
    ULONG_PTR                 dwReserved1;  /* for the display driver */
    /* DirectX 6 */
    ULONG_PTR                 dwDDRAWReserved1;
    ULONG_PTR                 dwDDRAWReserved2;
    ULONG_PTR                 dwDDRAWReserved3;
} DDRAWI_DDRAWPALETTE_LCL;

/* --- Clipper (only the interface object; the rest is runtime-private) */
typedef struct _DDRAWI_DDRAWCLIPPER_INT {
    LPVOID                    lpVtbl;
    LPDDRAWI_DDRAWCLIPPER_LCL lpLcl;
    LPDDRAWI_DDRAWCLIPPER_INT lpLink;
    DWORD                     dwIntRefCnt;
} DDRAWI_DDRAWCLIPPER_INT;

/* ------------------------------------------------------------------ */
/* DX8+ format list entries (DDPIXELFORMAT with DDPF_D3DFORMAT)        */
/* ------------------------------------------------------------------ */

/* In a texture format list entry: dwFourCC holds a D3DFORMAT, the
 * dwOperations member D3DFORMAT_OP_* bits, MultiSampleCaps the
 * D3DMULTISAMPLE_TYPE masks for flip and blt, and
 * dwPrivateFormatBitCount the bit depth of private formats. */
#define DDPF_NOVEL_TEXTURE_FORMAT   0x00100000L
#define DDPF_D3DFORMAT              0x00200000L

#define D3DFORMAT_OP_TEXTURE                              0x00000001L
#define D3DFORMAT_OP_VOLUMETEXTURE                        0x00000002L
#define D3DFORMAT_OP_CUBETEXTURE                          0x00000004L
#define D3DFORMAT_OP_OFFSCREEN_RENDERTARGET               0x00000008L
#define D3DFORMAT_OP_SAME_FORMAT_RENDERTARGET             0x00000010L
#define D3DFORMAT_OP_ZSTENCIL                             0x00000040L
#define D3DFORMAT_OP_ZSTENCIL_WITH_ARBITRARY_COLOR_DEPTH  0x00000080L
#define D3DFORMAT_OP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET 0x00000100L
#define D3DFORMAT_OP_DISPLAYMODE                          0x00000400L
#define D3DFORMAT_OP_3DACCELERATION                       0x00000800L
#define D3DFORMAT_OP_PIXELSIZE                            0x00001000L
#define D3DFORMAT_OP_CONVERT_TO_ARGB                      0x00002000L
#define D3DFORMAT_OP_OFFSCREENPLAIN                       0x00004000L
#define D3DFORMAT_OP_SRGBREAD                             0x00008000L
#define D3DFORMAT_OP_BUMPMAP                              0x00010000L
#define D3DFORMAT_OP_DMAP                                 0x00020000L
#define D3DFORMAT_OP_NOFILTER                             0x00040000L
#define D3DFORMAT_MEMBEROFGROUP_ARGB                      0x00080000L
#define D3DFORMAT_OP_SRGBWRITE                            0x00100000L
#define D3DFORMAT_OP_NOALPHABLEND                         0x00200000L
#define D3DFORMAT_OP_AUTOGENMIPMAP                        0x00400000L
#define D3DFORMAT_OP_VERTEXTEXTURE                        0x00800000L
#define D3DFORMAT_OP_NOTEXCOORDWRAPNORMIP                 0x01000000L

/* ------------------------------------------------------------------ */
/* GetDriverInfo GUIDs                                                 */
/* Defined (not just declared) in exactly one translation unit that    */
/* includes <initguid.h> first.                                        */
/* ------------------------------------------------------------------ */
DEFINE_GUID(GUID_MiscellaneousCallbacks,  0xefd60cc0, 0x49e7, 0x11d0, 0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a);
DEFINE_GUID(GUID_VideoPortCallbacks,      0xefd60cc1, 0x49e7, 0x11d0, 0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a);
DEFINE_GUID(GUID_ColorControlCallbacks,   0xefd60cc2, 0x49e7, 0x11d0, 0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a);
DEFINE_GUID(GUID_VideoPortCaps,           0xefd60cc3, 0x49e7, 0x11d0, 0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a);
DEFINE_GUID(GUID_D3DCallbacks2,           0x0ba584e1, 0x70b6, 0x11d0, 0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a);
DEFINE_GUID(GUID_D3DCallbacks3,           0xddf41230, 0xec0a, 0x11d0, 0xa9, 0xb6, 0x00, 0xaa, 0x00, 0xc0, 0x99, 0x3e);
DEFINE_GUID(GUID_NonLocalVidMemCaps,      0x86c4fa80, 0x8d84, 0x11d0, 0x94, 0xe8, 0x00, 0xc0, 0x4f, 0xc3, 0x41, 0x37);
DEFINE_GUID(GUID_KernelCallbacks,         0x80863800, 0x6b06, 0x11d0, 0x9b, 0x06, 0x00, 0xa0, 0xc9, 0x03, 0xa3, 0xb8);
DEFINE_GUID(GUID_KernelCaps,              0xffaa7540, 0x7aa8, 0x11d0, 0x9b, 0x06, 0x00, 0xa0, 0xc9, 0x03, 0xa3, 0xb8);
DEFINE_GUID(GUID_D3DExtendedCaps,         0x7de41f80, 0x9d93, 0x11d0, 0x89, 0xab, 0x00, 0xa0, 0xc9, 0x05, 0x41, 0x29);
DEFINE_GUID(GUID_ZPixelFormats,           0x93869880, 0x36cf, 0x11d1, 0x9b, 0x1b, 0x00, 0xaa, 0x00, 0xbb, 0xb8, 0xae);
DEFINE_GUID(GUID_DDMoreSurfaceCaps,       0x3b8a0466, 0xf269, 0x11d1, 0x88, 0x0b, 0x00, 0xc0, 0x4f, 0xd9, 0x30, 0xc5);
DEFINE_GUID(GUID_DDStereoMode,            0xf828169c, 0xa8e8, 0x11d2, 0xa1, 0xf2, 0x00, 0xa0, 0xc9, 0x83, 0xea, 0xf6);
DEFINE_GUID(GUID_OptSurfaceKmodeInfo,     0xe05c8472, 0x51d4, 0x11d1, 0x8c, 0xce, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8);
DEFINE_GUID(GUID_OptSurfaceUmodeInfo,     0x9d792804, 0x5fa8, 0x11d1, 0x8c, 0xd0, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8);
DEFINE_GUID(GUID_UserModeDriverInfo,      0xf0b0e8e2, 0x5f97, 0x11d1, 0x8c, 0xd0, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8);
DEFINE_GUID(GUID_UserModeDriverPassword,  0x97f861b6, 0x60a1, 0x11d1, 0x8c, 0xd0, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8);
DEFINE_GUID(GUID_D3DParseUnknownCommandCallback, 0x2e04ffa0, 0x98e4, 0x11d1, 0x8c, 0xe1, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8);
DEFINE_GUID(GUID_MotionCompCallbacks,     0xb1122b40, 0x5da5, 0x11d1, 0x8f, 0xcf, 0x00, 0xc0, 0x4f, 0xc2, 0x9b, 0x4e);
DEFINE_GUID(GUID_Miscellaneous2Callbacks, 0x406b2f00, 0x3e5a, 0x11d1, 0xb6, 0x40, 0x00, 0xaa, 0x00, 0xa1, 0xf9, 0x6a);

/* DX8: GetDriverInfo2 shares GUID_DDStereoMode (see d3dhal9x.h). */
#define GUID_GetDriverInfo2 GUID_DDStereoMode

DDI_EXTERN_C_END

#endif /* NV_DDRAWI9X_H */
