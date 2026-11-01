#include <windows.h>

/* The "fonts" resource holds LOGFONTs whose face name takes only the
 * string's bytes (upstream: an empty LF_FACESIZE before LOGFONT was
 * declared). <windows.h> declares LOGFONT with a 32-byte name, so
 * nvlegacy declares the resource's own form (drv16/FORKED.md); the output
 * is byte-identical to upstream's fonts.bin/fonts120.bin. */
typedef struct {
    short lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE  lfItalic, lfUnderline, lfStrikeOut, lfCharSet;
    BYTE  lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
    char  lfFaceName[];
} RESLOGFONT;
#define LOGFONT RESLOGFONT

LOGFONT OEMFixed = {
    OEM_FNT_HEIGHT,
    OEM_FNT_WIDTH,
    0,
    0,
    0,
    0,
    0,
    0,
    255,        /* Charset. */
    0,
    2,          /* Clip precision. */
    2,          /* Quality. */
    1,          /* Pitch. */
    "Terminal"  /* Font face. */
};

LOGFONT ANSIFixed = {
    12,         /* Width. */
    9,          /* Height. */
    0,
    0,
    0,
    0,
    0,
    0,
    0,          /* Charset. */
    0,
    2,          /* Clip precision. */
    2,          /* Quality. */
    1,          /* Pitch. */
    "Courier"   /* Font face. */
};

LOGFONT ANSIVar = {
    12,         /* Width. */
    9,          /* Height. */
    0,
    0,
    0,
    0,
    0,
    0,
    0,          /* Charset. */
    0,
    2,          /* Clip precision. */
    2,          /* Quality. */
    2,          /* Pitch. */
    "Helv"      /* Font face. */
};
