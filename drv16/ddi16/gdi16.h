/*
 * gdi16.h - what GDI and a Windows 9x display driver exchange, as seen
 * from nv50.drv (Open Watcom wcc, 16-bit): GDIINFO with the bit masks that
 * fill it, the objects GDI passes to the DDI entry points (DRAWMODE,
 * FONTINFO, TEXTXFORM, the physical bitmap, the PDEVICE handle) and the
 * Control() escape numbers that <windows.h> lacks.
 *
 * Part of nvlegacy (MIT licence). Written for this project; provenance and
 * the layout check that keeps it honest: drv16/ddi16/SOURCES.md
 * (make drv16-check). Identifiers are spelled as in the Windows 95/98 DDK,
 * so its documentation can be searched for them.
 *
 * Requirements on the including file:
 *  - <windows.h> first, with its GDI part (NOGDI and NOBITMAP unset): this
 *    header takes RECT, POINT, RGBQUAD, BITMAPINFO and the GetDeviceCaps()
 *    masks from there rather than declaring a second copy;
 *  - hal32/ddi on the include path: the DirectDraw escape (DCICOMMAND,
 *    DCICMD) lives in ddhandoff9x.h, shared with the 32-bit HAL.
 *
 * Packing: GDI's structures were defined in assembler and carry no padding.
 * Everything declared here is packed to 1 byte, so the result does not
 * depend on the -zp option of the file that includes it. Only FONTINFO and
 * TEXTXFORM actually have a member at an odd offset.
 */
#ifndef NV_DRV16_GDI16_H
#define NV_DRV16_GDI16_H

#ifndef _INC_WINDOWS
#error "gdi16.h: include <windows.h> first"
#endif
#if defined(NOGDI) || defined(NOBITMAP)
#error "gdi16.h: needs the GDI types of <windows.h>; do not define NOGDI or NOBITMAP"
#endif

#include "ddhandoff9x.h"

#pragma pack(__push, 1)

/* ------------------------------------------------------------- Enable() */

/* Enable(lpDevice, wStyle, ...): the low bit of wStyle selects what GDI
 * wants back. With InquireInfo the buffer is a GDIINFO to fill in; with
 * EnableDevice it is the PDEVICE to initialise. InfoContext is or'ed in
 * when the request is for an information context only (no drawing). */
#define EnableDevice            0x0000
#define InquireInfo             0x0001
#define InfoContext             0x8000

/* --------------------------------------------------------------- GDIINFO */

/* A coordinate pair inside GDIINFO. Same size as <windows.h>'s POINT in
 * 16-bit code, but the members are named differently in the DDK. */
typedef struct tagPTTYPE {
    short       xcoord;
    short       ycoord;
} PTTYPE;

/* The device description a driver returns from Enable(InquireInfo).
 * 110 bytes; every member is 16-bit or a PTTYPE. */
typedef struct tagGDIINFO {
    short       dpVersion;          /* driver interface version, 0x0400 */
    short       dpTechnology;       /* DT_* */
    short       dpHorzSize;         /* visible width, millimetres */
    short       dpVertSize;         /* visible height, millimetres */
    short       dpHorzRes;          /* pixels per scanline */
    short       dpVertRes;          /* scanlines */
    short       dpBitsPixel;        /* colour depth per plane */
    short       dpPlanes;
    short       dpNumBrushes;       /* -1: more than a short can count */
    short       dpNumPens;
    short       dpCapsFE;           /* FEC_*, far-east text */
    short       dpNumFonts;
    short       dpNumColors;        /* entries of the static colour table */
    short       dpDEVICEsize;       /* bytes GDI allocates for the PDEVICE */
    WORD        dpCurves;           /* CC_* */
    WORD        dpLines;            /* LC_* */
    WORD        dpPolygonals;       /* PC_* */
    WORD        dpText;             /* TC_* */
    WORD        dpClip;             /* CP_* */
    WORD        dpRaster;           /* RC_* */
    short       dpAspectX;          /* relative pixel width ... */
    short       dpAspectY;          /* ... height ... */
    short       dpAspectXY;         /* ... and diagonal */
    short       dpStyleLen;         /* styled-line dash unit */
    /* Window and viewport extents for the metric (low/high), English
     * (low/high) and twips mapping modes. */
    PTTYPE      dpMLoWin;
    PTTYPE      dpMLoVpt;
    PTTYPE      dpMHiWin;
    PTTYPE      dpMHiVpt;
    PTTYPE      dpELoWin;
    PTTYPE      dpELoVpt;
    PTTYPE      dpEHiWin;
    PTTYPE      dpEHiVpt;
    PTTYPE      dpTwpWin;
    PTTYPE      dpTwpVpt;
    short       dpLogPixelsX;       /* logical DPI */
    short       dpLogPixelsY;
    short       dpDCManage;         /* DC_* */
    WORD        dpCaps1;            /* C1_* */
    short       futureuse4;
    short       futureuse5;
    short       futureuse6;
    short       futureuse7;
    WORD        dpNumPalReg;        /* palette size; 0 unless RC_PALETTE */
    WORD        dpPalReserved;      /* static entries in the palette */
    WORD        dpColorRes;         /* DAC bits, summed over R, G and B */
} GDIINFO, FAR *LPGDIINFO;

/* dpTechnology. <windows.h> has the first seven unless NOGDICAPMASKS. */
#ifdef NOGDICAPMASKS
#define DT_PLOTTER              0
#define DT_RASDISPLAY           1
#define DT_RASPRINTER           2
#define DT_RASCAMERA            3
#define DT_CHARSTREAM           4
#define DT_METAFILE             5
#define DT_DISPFILE             6
#endif
#define DT_JUMBO                11

/* dpCurves, dpLines, dpPolygonals, dpClip, dpText, dpRaster: what the
 * driver draws itself. A DIB engine minidriver mostly copies what
 * DIB_Enable reported and adds RC_* bits for its own entry points.
 * <windows.h> declares the Windows 3.1 subset of these families (for
 * GetDeviceCaps) unless NOGDICAPMASKS is set; the extra members follow
 * each block. RC_NONE is not declared: Watcom's <windows.h> defines it to
 * nothing. */
#ifdef NOGDICAPMASKS
#define CC_NONE                 0x0000
#define CC_CIRCLES              0x0001
#define CC_PIE                  0x0002
#define CC_CHORD                0x0004
#define CC_ELLIPSES             0x0008
#define CC_WIDE                 0x0010
#define CC_STYLED               0x0020
#define CC_WIDESTYLED           0x0040
#define CC_INTERIORS            0x0080
#define CC_ROUNDRECT            0x0100
#endif
#define CC_POLYBEZIER           0x0200

#ifdef NOGDICAPMASKS
#define LC_NONE                 0x0000
#define LC_POLYLINE             0x0002
#define LC_MARKER               0x0004
#define LC_POLYMARKER           0x0008
#define LC_WIDE                 0x0010
#define LC_STYLED               0x0020
#define LC_WIDESTYLED           0x0040
#define LC_INTERIORS            0x0080
#endif
#define LC_POLYSCANLINE         0x0001

#ifdef NOGDICAPMASKS
#define PC_NONE                 0x0000
#define PC_POLYGON              0x0001
#define PC_RECTANGLE            0x0002
#define PC_WINDPOLYGON          0x0004
#define PC_SCANLINE             0x0008
#define PC_WIDE                 0x0010
#define PC_STYLED               0x0020
#define PC_WIDESTYLED           0x0040
#define PC_INTERIORS            0x0080
#endif
#define PC_ALTPOLYGON           0x0001  /* = PC_POLYGON (even-odd fill) */
#define PC_TRAPEZOID            0x0004  /* = PC_WINDPOLYGON */
#define PC_POLYPOLYGON          0x0100

#ifdef NOGDICAPMASKS
#define CP_NONE                 0x0000
#define CP_RECTANGLE            0x0001
#define CP_REGION               0x0002
#endif
#define CP_REGION32             0x0004

#ifdef NOGDICAPMASKS
#define TC_OP_CHARACTER         0x0001
#define TC_OP_STROKE            0x0002
#define TC_CP_STROKE            0x0004
#define TC_CR_90                0x0008
#define TC_CR_ANY               0x0010
#define TC_SF_X_YINDEP          0x0020
#define TC_SA_DOUBLE            0x0040
#define TC_SA_INTEGER           0x0080
#define TC_SA_CONTIN            0x0100
#define TC_EA_DOUBLE            0x0200
#define TC_IA_ABLE              0x0400
#define TC_UA_ABLE              0x0800
#define TC_SO_ABLE              0x1000
#define TC_RA_ABLE              0x2000
#define TC_VA_ABLE              0x4000
#define TC_RESERVED             0x8000
#endif

#ifdef NOGDICAPMASKS
#define RC_BITBLT               0x0001
#define RC_BANDING              0x0002
#define RC_SCALING              0x0004
#define RC_BITMAP64             0x0008
#define RC_GDI20_OUTPUT         0x0010
#define RC_GDI20_STATE          0x0020
#define RC_SAVEBITMAP           0x0040
#define RC_DI_BITMAP            0x0080
#define RC_PALETTE              0x0100
#define RC_DIBTODEV             0x0200
#define RC_BIGFONT              0x0400
#define RC_STRETCHBLT           0x0800
#define RC_FLOODFILL            0x1000
#define RC_STRETCHDIB           0x2000
#define RC_OP_DX_OUTPUT         0x4000
#define RC_DEVBITS              0x8000
#endif

/* dpDCManage: how GDI shares a PDEVICE between DCs on the same
 * device/output pair. A display driver sets DC_IgnoreDFNP. */
#define DC_SPDevice             0x0001
#define DC_1PDevice             0x0002
#define DC_IgnoreDFNP           0x0004

/* dpCaps1. Bit 1 carries a TC_ name in the DDK although it lives here. */
#define C1_TRANSPARENT          0x0001
#define TC_TT_ABLE              0x0002  /* TrueType output, natively or via the engine */
#define C1_TT_CR_ANY            0x0004  /* rotated TrueType */
#define C1_EMF_COMPLIANT        0x0008
#define C1_DIBENGINE            0x0010  /* the driver is built on DIBENG */
#define C1_GAMMA_RAMP           0x0020
#define C1_ICM                  0x0040
#define C1_REINIT_ABLE          0x0080  /* has a working ReEnable() */
#define C1_GLYPH_INDEX          0x0100
#define C1_BIT_PACKED           0x0200  /* glyph bitmap formats accepted */
#define C1_BYTE_PACKED          0x0400
#define C1_COLORCURSOR          0x0800  /* colour cursors, SetCursor at interrupt time */
#define C1_CMYK_ABLE            0x1000
#define C1_SLOW_CARD            0x2000  /* tells GDI the card draws next to nothing itself */

/* dpCapsFE */
#define FEC_TT_DBCS             0x0020
#define FEC_WIFE_ABLE           0x0080

/* ------------------------------------------------- objects GDI passes on */

/* RealizeObject() wStyle: which kind of logical object to realise. A
 * negative value asks the driver to drop a realisation it made. */
#ifndef OBJ_PEN
#define OBJ_PEN                 1
#endif
#ifndef OBJ_BRUSH
#define OBJ_BRUSH               2
#endif
#define OBJ_FONT                3

/* The device a DDI call draws on: either the driver's PDEVICE (for a DIB
 * engine driver a DIBENGINE, dibeng16.h) or a memory bitmap (PHYSBITMAP).
 * pdType tells them apart: 0 for a bitmap, non-zero for a device. */
typedef struct tagPDEVICE {
    short       pdType;
} PDEVICE;

/* Pointers GDI hands through the DDI. They stay untyped, as in the DDK
 * sample drivers, because one parameter can point at either kind of
 * device and the physical objects are the driver's (or DIBENG's) own
 * formats: LPPDEVICE a PDEVICE/DIBENGINE/PHYSBITMAP, LPPBRUSH and LPBRUSH
 * a realised brush, LPPPEN a realised pen, LPPCOLOR a physical colour. */
typedef LPVOID      LPPDEVICE;
typedef LPVOID      LPPPEN;
typedef LPVOID      LPPBRUSH;
typedef LPVOID      LPBRUSH;
typedef LPVOID      LPPCOLOR;

/* Character width tables (ExtTextOut lpCharWidths). */
typedef short FAR   *LPSHORT;

/* Physical (device) bitmap: GDI's description of a memory bitmap. The DDK
 * calls it BITMAP; <windows.h> uses that name for the logical bitmap,
 * which matches the first seven members here, so this one is renamed. */
typedef struct tagPHYSBITMAP {
    short       bmType;             /* 0: memory bitmap (see PDEVICE) */
    WORD        bmWidth;            /* pixels */
    WORD        bmHeight;           /* scanlines */
    WORD        bmWidthBytes;       /* bytes per scanline of one plane */
    BYTE        bmPlanes;
    BYTE        bmBitsPixel;
    BYTE FAR    *bmBits;            /* first byte of the bits */
    DWORD       bmWidthPlanes;      /* bmWidthBytes * bmHeight */
    BYTE FAR    *bmlpPDevice;       /* owning PDEVICE, if any */
    WORD        bmSegmentIndex;     /* bitmaps larger than 64 KB: selector step */
    WORD        bmScanSegment;      /* scanlines per segment */
    WORD        bmFillBytes;        /* unused bytes at the end of a segment */
    WORD        futureUse4;
    WORD        futureUse5;
} PHYSBITMAP, FAR *LPPHYSBITMAP;

/* Drawing state of a DC as the DDI sees it (BitBlt, Output, text). */
typedef struct tagDRAWMODE {
    short       Rop2;               /* R2_* of <windows.h> */
    short       bkMode;             /* TRANSPARENT, OPAQUE or BKMODE_* */
    DWORD       bkColor;            /* physical colours */
    DWORD       TextColor;
    short       TBreakExtra;        /* text justification state */
    short       BreakExtra;
    short       BreakErr;
    short       BreakRem;
    short       BreakCount;
    short       CharExtra;
    DWORD       LbkColor;           /* the same colours, logical */
    DWORD       LTextColor;
    DWORD       ICMCXform;          /* colour-matching transform handle */
    short       StretchBltMode;     /* STRETCH_* of <windows.h> */
    DWORD       eMiterLimit;
} DRAWMODE, FAR *LPDRAWMODE;

/* bkMode values beyond TRANSPARENT (1) and OPAQUE (2). */
#define BKMODE_TRANSPARENT      1
#define BKMODE_OPAQUE           2
#define BKMODE_LEVEL1           3
#define BKMODE_LEVEL2           4
#define BKMODE_LEVEL3           5
#define BKMODE_TRANSLATE        6

/* A realised font: the .FNT header from dfType on, followed by the
 * character table (variable length; DF_MAPSIZE only sizes the
 * declaration). */
#ifndef DF_MAPSIZE
#define DF_MAPSIZE              1
#endif

typedef struct tagFONTINFO {
    short       dfType;             /* PF_* */
    short       dfPoints;
    short       dfVertRes;
    short       dfHorizRes;
    short       dfAscent;
    short       dfInternalLeading;
    short       dfExternalLeading;
    BYTE        dfItalic;
    BYTE        dfUnderline;
    BYTE        dfStrikeOut;
    short       dfWeight;           /* offset 17 */
    BYTE        dfCharSet;
    short       dfPixWidth;         /* 0 for a proportional font */
    short       dfPixHeight;
    BYTE        dfPitchAndFamily;
    short       dfAvgWidth;
    short       dfMaxWidth;
    BYTE        dfFirstChar;
    BYTE        dfLastChar;
    BYTE        dfDefaultChar;      /* relative to dfFirstChar */
    BYTE        dfBreakChar;        /* likewise */
    short       dfWidthBytes;
    DWORD       dfDevice;           /* offsets of the device and face names */
    DWORD       dfFace;
    DWORD       dfBitsPointer;      /* set by GDI when it loads the font */
    DWORD       dfBitsOffset;       /* glyph bits, or an address if PF_BITS_IS_ADDRESS */
    BYTE        dfReservedByte;
    WORD        dfMaps[DF_MAPSIZE];
} FONTINFO, FAR *LPFONTINFO;

/* FONTINFO.dfType. The two low bits give the font kind. */
#define PF_RASTER_TYPE          0
#define PF_VECTOR_TYPE          1
#define PF_OTHER1_TYPE          2
#define PF_OTHER2_TYPE          3
#define PF_BITS_IS_ADDRESS      0x0004
#define PF_WIFE_TYPE            0x0008
#define PF_GLYPH_INDEX          0x0020
#define PF_DEVICE_REALIZED      0x0080

/* The transformation GDI asks for when it realises a font or draws text. */
typedef struct tagTEXTXFORM {
    short       ftHeight;
    short       ftWidth;
    short       ftEscapement;
    short       ftOrientation;
    short       ftWeight;
    BYTE        ftItalic;
    BYTE        ftUnderline;
    BYTE        ftStrikeOut;
    BYTE        ftOutPrecision;
    BYTE        ftClipPrecision;
    WORD        ftAccelerator;      /* offset 15 */
    short       ftOverhang;
} TEXTXFORM, FAR *LPTEXTXFORM;

/* ---------------------------------------------------------- Control() */

/* Escapes a display driver answers besides those in <windows.h>
 * (QUERYESCSUPPORT, GETCOLORTABLE, SETCOLORTABLE, MOUSETRAILS, ...) and
 * DCICOMMAND (ddhandoff9x.h). QUERYDIBSUPPORT's input is a BITMAPINFO,
 * its output a DWORD of QDI_* bits. */
#define QUERYDIBSUPPORT         3073
#define QDI_SETDIBITS           0x0001
#define QDI_GETDIBITS           0x0002
#define QDI_DIBTOSCREEN         0x0004
#define QDI_STRETCHDIB          0x0008

#pragma pack(__pop)

#endif /* NV_DRV16_GDI16_H */
