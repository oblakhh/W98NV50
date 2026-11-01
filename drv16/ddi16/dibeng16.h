/*
 * dibeng16.h - the Windows 9x DIB engine (DIBENG.DLL) as a minidriver uses
 * it: the DIBENGINE PDEVICE, its flag words, the engine's physical pen and
 * brush formats, and the engine's exports.
 *
 * Part of nvlegacy (MIT licence). Written for this project; provenance and
 * the layout check: drv16/ddi16/SOURCES.md (make drv16-check). Names are
 * the DDK's.
 *
 * How nv50.drv uses it: GDI calls the driver's DDI entry points with the
 * driver's PDEVICE, which is a DIBENGINE describing the visible surface.
 * Anything the driver does not accelerate is forwarded to the DIB_* export
 * of the same name, which draws into the surface in software. Before the
 * engine touches video memory it calls deBeginAccess (and deEndAccess
 * after), which is where an accelerated driver waits for the GPU.
 *
 * Imports are by ordinal; drv16/ddi16/dibeng.lbc builds the import library
 * (wlib -b -q -n -fo -ii @dibeng.lbc dibeng.lib). The ordinal is noted at
 * each prototype.
 *
 * Include <windows.h> and gdi16.h first. Structures are packed to 1 byte
 * (see gdi16.h); all of them come out the same at -zp2.
 */
#ifndef NV_DRV16_DIBENG16_H
#define NV_DRV16_DIBENG16_H

#ifndef NV_DRV16_GDI16_H
#error "dibeng16.h: include gdi16.h first"
#endif

#pragma pack(__push, 1)

/* DIBENGINE.deVersion and deType of a minidriver's PDEVICE. */
#define VER_DIBENG              0x0400
#define TYPE_DIBENG             0x5250  /* 'RP' */

/* Edge of the engine's pattern brushes, in pixels (8x8). */
#define BRUSHSIZE               8

/* The PDEVICE of a DIB engine driver; the engine describes its own
 * bitmaps with it too. The surface address is a 48-bit far pointer split into
 * deBitsOffset and deBitsSelector. 48 bytes. */
typedef struct tagDIBENGINE {
    WORD            deType;         /* TYPE_DIBENG for a device */
    WORD            deWidth;        /* pixels */
    WORD            deHeight;       /* scanlines */
    WORD            deWidthBytes;   /* bytes per scanline */
    BYTE            dePlanes;       /* 1 */
    BYTE            deBitsPixel;    /* 1, 4, 8, 16, 24 or 32 */
    DWORD           deReserved1;
    DWORD           deDeltaScan;    /* from one scanline to the next; negative for bottom-up */
    LPBYTE          delpPDevice;
    DWORD           deBitsOffset;   /* surface: 32-bit offset ... */
    WORD            deBitsSelector; /* ... into this selector */
    WORD            deFlags;        /* MINIDRIVER, VRAM, BUSY, ... */
    WORD            deVersion;      /* VER_DIBENG */
    LPBITMAPINFO    deBitmapInfo;   /* format and colour table of the surface */
    /* Called by the engine around its own access to the surface, with the
     * arguments of DIB_BeginAccess / DIB_EndAccess. */
    VOID (WINAPI *deBeginAccess)(LPPDEVICE lpDevice, WORD wLeft, WORD wTop,
                                 WORD wRight, WORD wBottom, WORD wFlags);
    VOID (WINAPI *deEndAccess)(LPPDEVICE lpDevice, WORD wFlags);
    DWORD           deDriverReserved; /* the minidriver's own */
} DIBENGINE, FAR *LPDIBENGINE;

/* Older names of the two callbacks. */
#define deCursorExclude         deBeginAccess
#define deCursorUnexclude       deEndAccess

/* DIBENGINE.deFlags. */
#define MINIDRIVER              0x0001  /* the PDEVICE belongs to a display minidriver */
#define PALETTIZED              0x0002  /* indexed colour with a hardware palette */
#define SELECTEDDIB             0x0004  /* a DIB section selected into a DC */
#define OFFSCREEN               0x0008  /* surface lives in off-screen video memory */
#define BUSY                    0x0010  /* surface must not be drawn on now (locked, or switched away) */
#define NOT_FRAMEBUFFER         0x0020  /* no CPU access to the surface at all */
#define FIVE6FIVE               0x0040  /* 16 bpp is R5G6B5, not X1R5G5B5 */
#define NON64KBANK              0x0080
#define DITHER256               0x0200
#define CTCHANGE                0x0400  /* colour table was modified */
#define VGADITHER               0x0800
#define PALETTE_XLAT            0x1000  /* background palette translation active */
#define BANKEDSCAN              0x2000  /* banked, scanlines may straddle a bank */
#define BANKEDVRAM              0x4000  /* banked memory behind VFLATD */
#define VRAM                    0x8000  /* surface is video memory */

#define BUSY_BIT                4       /* bit number of BUSY */

/* wFlags of DIB_BeginAccess / DIB_EndAccess and the callbacks. */
#define FB_ACCESS               0x0001
#define CURSOREXCLUDE           0x0008

/* Flag in the high byte of a physical colour. */
#define GREY_BIT                0x40

/* One entry of the engine's colour table (deBitmapInfo->bmiColors):
 * RGBQUAD's byte order, flags where RGBQUAD has rgbReserved. */
typedef struct tagDIBColorEntry {
    BYTE        dceBlue;
    BYTE        dceGreen;
    BYTE        dceRed;
    BYTE        dceFlags;
} DIBColorEntry;

/* DIBColorEntry.dceFlags. */
#define MAPTOWHITE              0x01
#define NONSTATIC               0x80    /* not one of the reserved system colours */

/* ------------------------------------------------- physical pen and brushes */

/* A pen as DIB_RealizeObject(OBJ_PEN) leaves it. */
typedef struct tagDIB_Pen {
    WORD        dpPenStyle;
    BYTE        dpPenFlags;
    BYTE        dpPenBpp;
    DWORD       dpPenMono;
    DWORD       dpPenColor;
} DIB_Pen;

/* A brush as DIB_RealizeObject(OBJ_BRUSH) leaves it, one layout per
 * surface depth. All start with the same 14-byte header; the 8x8 pattern
 * follows as a 1 bpp image, a transparency mask and the colour pixels
 * (BRUSHSIZE rows, depth/8 * BRUSHSIZE bytes each, 4 bytes for 1 and 4 bpp). */
typedef struct tagDIB_Brush1 {
    BYTE        dp1BrushFlags;      /* COLORSOLID, MONOSOLID, ... */
    BYTE        dp1BrushBpp;
    WORD        dp1BrushStyle;      /* BS_* of <windows.h> */
    DWORD       dp1FgColor;         /* physical colours */
    WORD        dp1Hatch;           /* HS_* when BS_HATCHED */
    DWORD       dp1BgColor;
    BYTE        dp1BrushMono[BRUSHSIZE * 4];
    BYTE        dp1BrushMask[BRUSHSIZE * 4];
    BYTE        dp1BrushBits[BRUSHSIZE * 4];
} DIB_Brush1;

typedef struct tagDIB_Brush4 {
    BYTE        dp4BrushFlags;
    BYTE        dp4BrushBpp;
    WORD        dp4BrushStyle;
    DWORD       dp4FgColor;
    WORD        dp4Hatch;
    DWORD       dp4BgColor;
    BYTE        dp4BrushMono[BRUSHSIZE * 4];
    BYTE        dp4BrushMask[BRUSHSIZE * 4];
    BYTE        dp4BrushBits[BRUSHSIZE * 4];
} DIB_Brush4;

typedef struct tagDIB_Brush8 {
    BYTE        dp8BrushFlags;
    BYTE        dp8BrushBpp;
    WORD        dp8BrushStyle;
    DWORD       dp8FgColor;
    WORD        dp8Hatch;
    DWORD       dp8BgColor;
    BYTE        dp8BrushMono[BRUSHSIZE * 4];
    BYTE        dp8BrushMask[BRUSHSIZE * 4];
    BYTE        dp8BrushBits[BRUSHSIZE * 8];
} DIB_Brush8;

typedef struct tagDIB_Brush16 {
    BYTE        dp16BrushFlags;
    BYTE        dp16BrushBpp;
    WORD        dp16BrushStyle;
    DWORD       dp16FgColor;
    WORD        dp16Hatch;
    DWORD       dp16BgColor;
    BYTE        dp16BrushMono[BRUSHSIZE * 4];
    BYTE        dp16BrushMask[BRUSHSIZE * 4];
    BYTE        dp16BrushBits[BRUSHSIZE * 16];
} DIB_Brush16;

typedef struct tagDIB_Brush24 {
    BYTE        dp24BrushFlags;
    BYTE        dp24BrushBpp;
    WORD        dp24BrushStyle;
    DWORD       dp24FgColor;
    WORD        dp24Hatch;
    DWORD       dp24BgColor;
    BYTE        dp24BrushMono[BRUSHSIZE * 4];
    BYTE        dp24BrushMask[BRUSHSIZE * 4];
    BYTE        dp24BrushBits[BRUSHSIZE * 24];
} DIB_Brush24;

typedef struct tagDIB_Brush32 {
    BYTE        dp32BrushFlags;
    BYTE        dp32BrushBpp;
    WORD        dp32BrushStyle;
    DWORD       dp32FgColor;
    WORD        dp32Hatch;
    DWORD       dp32BgColor;
    BYTE        dp32BrushMono[BRUSHSIZE * 4];
    BYTE        dp32BrushMask[BRUSHSIZE * 4];
    BYTE        dp32BrushBits[BRUSHSIZE * 32];
} DIB_Brush32;

/* dp*BrushFlags. */
#define COLORSOLID              0x01    /* colour pattern is one colour */
#define MONOSOLID               0x02    /* mono pattern is one value */
#define PATTERNMONO             0x04    /* realised from a 1 bpp bitmap */
#define MONOVALID               0x08    /* dp*BrushMono is filled in */
#define MASKVALID               0x10    /* dp*BrushMask is filled in */
#define PRIVATEDATA             0x20    /* free for the minidriver */

#pragma pack(__pop)

/* ---------------------------------------------------------------- exports */

/* The DDI entry points, each the engine's implementation of the driver
 * entry point without the DIB_ prefix (ordinals 1..30). */
BOOL  WINAPI DIB_BitBlt(LPPDEVICE lpDestDev, WORD wDestX, WORD wDestY,
                        LPPDEVICE lpSrcDev, WORD wSrcX, WORD wSrcY,
                        WORD wXext, WORD wYext, DWORD dwRop3,
                        LPBRUSH lpPBrush, LPDRAWMODE lpDrawMode);                   /* @1 */
DWORD WINAPI DIB_ColorInfo(LPPDEVICE lpDestDev, DWORD dwColorin,
                           LPPCOLOR lpPColor);                                      /* @2 */
LONG  WINAPI DIB_Control(LPPDEVICE lpDevice, UINT function,
                         LPVOID lpInput, LPVOID lpOutput);                          /* @3 */
VOID  WINAPI DIB_Disable(LPPDEVICE lpDestDev);                                      /* @4 */
UINT  WINAPI DIB_Enable(LPPDEVICE lpDevice, WORD wStyle, LPSTR lpDeviceType,
                        LPSTR lpOutputFile, LPVOID lpStuff);                        /* @5 */
WORD  WINAPI DIB_EnumDFonts(LPPDEVICE lpDestDev, LPSTR lpFaceName,
                            FARPROC lpCallbackFunc, LPVOID lpClientData);           /* @6 */
/* @7 DIB_EnumObj: in dibeng.lbc; no prototype, no reference gives its parameters */
WORD  WINAPI DIB_Output(LPPDEVICE lpDestDev, WORD wStyle, WORD wCount,
                        LPPOINT lpPoints, LPPPEN lpPPen, LPPBRUSH lpPBrush,
                        LPDRAWMODE lpDrawMode, LPRECT lpClipRect);                  /* @8 */
DWORD WINAPI DIB_Pixel(LPPDEVICE lpDestDev, WORD X, WORD Y, DWORD dwPhysColor,
                       LPDRAWMODE lpDrawMode);                                      /* @9 */
DWORD WINAPI DIB_RealizeObject(LPPDEVICE lpDestDev, WORD wStyle,
                               LPVOID lpInObj, LPVOID lpOutObj,
                               LPTEXTXFORM lpTextXForm);                            /* @10 */
DWORD WINAPI DIB_StrBlt(LPPDEVICE lpDestDev, WORD wDestXOrg, WORD wDestYOrg,
                        LPRECT lpClipRect, LPSTR lpString, WORD wCount,
                        LPFONTINFO lpFontInfo, LPDRAWMODE lpDrawMode,
                        LPTEXTXFORM lpTextXForm);                                   /* @11 */
WORD  WINAPI DIB_ScanLR(LPPDEVICE lpDestDev, WORD X, WORD Y, DWORD dwPhysColor,
                        WORD wStyle);                                               /* @12 */
WORD  WINAPI DIB_DeviceMode(HWND hWnd, HINSTANCE hInst, LPVOID lpDeviceType,
                            LPVOID lpOutputFile);                                   /* @13 */
/* wCount < 0: measure only (GetTextExtent), nothing is drawn. */
DWORD WINAPI DIB_ExtTextOut(LPPDEVICE lpDestDev, WORD wDestXOrg, WORD wDestYOrg,
                            LPRECT lpClipRect, LPSTR lpString, short wCount,
                            LPFONTINFO lpFontInfo, LPDRAWMODE lpDrawMode,
                            LPTEXTXFORM lpTextXForm, LPSHORT lpCharWidths,
                            LPRECT lpOpaqueRect, WORD wOptions);                    /* @14 */
WORD  WINAPI DIB_GetCharWidth(LPPDEVICE lpDestDev, LPWORD lpBuffer,
                              WORD wFirstChar, WORD wLastChar,
                              LPFONTINFO lpFontInfo, LPDRAWMODE lpDrawMode,
                              LPTEXTXFORM lpFontTrans);                             /* @15 */
WORD  WINAPI DIB_DeviceBitmap(LPPDEVICE lpDestDev, WORD wCommand,
                              LPPHYSBITMAP lpBitmap, LPSTR lpBits);                 /* @16 */
/* @17 DIB_FastBorder: likewise */
WORD  WINAPI DIB_SetAttribute(LPPDEVICE lpDevice, WORD wStateNum, WORD wIndex,
                              DWORD dwAttribute);                                   /* @18 */
VOID  WINAPI DIB_DibBlt(LPPDEVICE lpBitmap, WORD fGet, WORD iStart, WORD cScans,
                        LPSTR lpDIBits, LPBITMAPINFO lpBitmapInfo,
                        LPDRAWMODE lpDrawMode, LPINT lpTranslate);                  /* @19 */
WORD  WINAPI DIB_CreateDIBitmap(void);                                              /* @20 */
WORD  WINAPI DIB_DibToDevice(LPPDEVICE lpDestDev, WORD X, WORD Y, WORD iScan,
                             WORD cScans, LPRECT lpClipRect,
                             LPDRAWMODE lpDrawMode, LPSTR lpDIBits,
                             LPBITMAPINFO lpBitmapInfo, LPINT lpTranslate);         /* @21 */
VOID  WINAPI DIB_SetPalette(WORD nStartIndex, WORD nNumEntries,
                            LPVOID lpPalette);                                      /* @22 */
VOID  WINAPI DIB_GetPalette(WORD nStartIndex, WORD nNumEntries,
                            LPRGBQUAD lpPalette);                                   /* @23 */
VOID  WINAPI DIB_SetPaletteTranslate(LPWORD lpIndexes);                             /* @24 */
VOID  WINAPI DIB_GetPaletteTranslate(LPWORD lpIndexes);                             /* @25 */
/* @26 DIB_UpdateColors: likewise (DIB_UpdateColorsExt has one) */
BOOL  WINAPI DIB_StretchBlt(LPPDEVICE lpDestDev, WORD wDestX, WORD wDestY,
                            WORD wDestWidth, WORD wDestHeight,
                            LPPDEVICE lpSrcDev, WORD wSrcX, WORD wSrcY,
                            WORD wSrcWidth, WORD wSrcHeight, DWORD dwRop3,
                            LPBRUSH lpPBrush, LPDRAWMODE lpDrawMode,
                            LPRECT lpClipRect);                                     /* @27 */
BOOL  WINAPI DIB_StretchDIBits(LPPDEVICE lpDestDev, WORD fGet,
                               WORD wDestX, WORD wDestY, WORD wDestWidth,
                               WORD wDestHeight, WORD wSrcX, WORD wSrcY,
                               WORD wSrcWidth, WORD wSrcHeight, LPVOID lpBits,
                               LPBITMAPINFO lpInfo, LPINT lpTranslate,
                               DWORD dwRop3, LPBRUSH lpPBrush,
                               LPDRAWMODE lpDrawMode, LPRECT lpClipRect);           /* @28 */
BOOL  WINAPI DIB_SelectBitmap(LPPDEVICE lpDevice, LPPHYSBITMAP lpPrevBitmap,
                              LPPHYSBITMAP lpBitmap, DWORD fFlags);                 /* @29 */
BOOL  WINAPI DIB_BitmapBits(LPPDEVICE lpDevice, DWORD fFlags, DWORD dwCount,
                            LPSTR lpBits);                                          /* @30 */

/* Software cursor and surface access (ordinals 101..106). The cursor
 * calls take the PDEVICE last. */
VOID  WINAPI DIB_Inquire(LPVOID lpCursorInfo);                                      /* @101 */
VOID  WINAPI DIB_SetCursorExt(LPVOID lpCursorShape, LPPDEVICE lpDevice);            /* @102 */
VOID  WINAPI DIB_MoveCursorExt(WORD absX, WORD absY, LPPDEVICE lpDevice);           /* @103 */
VOID  WINAPI DIB_CheckCursorExt(LPPDEVICE lpDevice);                                /* @104 */
VOID  WINAPI DIB_BeginAccess(LPPDEVICE lpDevice, WORD wLeft, WORD wTop,
                             WORD wRight, WORD wBottom, WORD wFlags);               /* @105 */
VOID  WINAPI DIB_EndAccess(LPPDEVICE lpDevice, WORD wFlags);                        /* @106 */

/* Builds a DIBENGINE for a surface described by lpInfo at lpBits
 * (ordinal 300). Careful: the result comes back in EAX, not in DX:AX as
 * the declaration below makes a 16-bit caller expect, so call it through
 * a small #pragma aux wrapper that moves the high word of EAX into DX. */
DWORD WINAPI CreateDIBPDevice(LPBITMAPINFO lpInfo, LPPDEVICE lpDevice,
                              LPVOID lpBits, WORD wFlags);                          /* @300 */

/* Variants that take the display's DIBENGINE as an extra, last argument
 * (ordinals 400..408). */
WORD  WINAPI DIB_RealizeObjectExt(LPPDEVICE lpDestDev, WORD wStyle,
                                  LPVOID lpInObj, LPVOID lpOutObj,
                                  LPTEXTXFORM lpTextXForm,
                                  LPPDEVICE lpDisplayDev);                          /* @400 */
/* @401 DIB_DibBltExt: in dibeng.lbc, no prototype */
WORD  WINAPI DIB_EnumObjExt(LPPDEVICE lpDestDev, WORD wStyle,
                            FARPROC lpCallbackFunc, LPVOID lpClientData,
                            LPPDEVICE lpDisplayDev);                                /* @402 */
/* The last two arguments are far pointers to driver callbacks. */
DWORD WINAPI DIB_ExtTextOutExt(LPPDEVICE lpDestDev, WORD wDestXOrg,
                               WORD wDestYOrg, LPRECT lpClipRect,
                               LPSTR lpString, WORD wCount,
                               LPFONTINFO lpFontInfo, LPDRAWMODE lpDrawMode,
                               LPTEXTXFORM lpTextXForm, LPSHORT lpCharWidths,
                               LPRECT lpOpaqueRect, WORD wOptions,
                               LPVOID lpDrawTextBitmap, LPVOID lpDrawRect);         /* @403 */
VOID  WINAPI DIB_UpdateColorsExt(WORD wStartX, WORD wStartY, WORD wExtX,
                                 WORD wExtY, LPWORD lpTranslate,
                                 LPPDEVICE lpDIBEngine);                            /* @404 */
VOID  WINAPI DIB_SetPaletteExt(WORD nStartIndex, WORD nNumEntries,
                               LPVOID lpPalette, LPPDEVICE lpDIBEngine);            /* @405 */
VOID  WINAPI DIB_GetPaletteExt(WORD nStartIndex, WORD nNumEntries,
                               LPRGBQUAD lpPalette, LPPDEVICE lpDIBEngine);         /* @406 */
VOID  WINAPI DIB_SetPaletteTranslateExt(LPWORD lpIndexes,
                                        LPPDEVICE lpDIBEngine);                     /* @407 */
VOID  WINAPI DIB_GetPaletteTranslateExt(LPWORD lpIndexes,
                                        LPPDEVICE lpDIBEngine);                     /* @408 */

#endif /* NV_DRV16_DIBENG16_H */
