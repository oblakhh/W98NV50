/*
 * valmode16.h - ValidateMode(), the display driver export with which the
 * Windows 9x display control panel asks whether a mode can be set before
 * it offers or tries it.
 *
 * Part of nvlegacy (MIT licence). Written for this project; provenance and
 * the layout check: drv16/ddi16/SOURCES.md (make drv16-check). Names are
 * the DDK's.
 *
 * nv50.drv exports ValidateMode by name; ordinal 700 is the customary one
 * (drv16/nv50.def). Include <windows.h> first.
 */
#ifndef NV_DRV16_VALMODE16_H
#define NV_DRV16_VALMODE16_H

#ifndef _INC_WINDOWS
#error "valmode16.h: include <windows.h> first"
#endif

#pragma pack(__push, 1)

/* The mode being asked about. 8 bytes in 16-bit code. */
typedef struct tagDISPVALMODE {
    UINT        dvmSize;            /* sizeof(DISPVALMODE) as the caller knows it */
    UINT        dvmBpp;             /* colour depth */
    int         dvmXRes;            /* pixels */
    int         dvmYRes;            /* scanlines */
} DISPVALMODE;

#pragma pack(__pop)

/* ValidateMode() answers. Anything but VALMODE_YES keeps the mode out of
 * the control panel's list; the reasons only change the message shown. */
#define VALMODE_YES             0
#define VALMODE_NO_WRONGDRV     1   /* this driver cannot drive the hardware */
#define VALMODE_NO_NOMEM        2   /* not enough video memory */
#define VALMODE_NO_NODAC        3   /* colour depth not supported */
#define VALMODE_NO_UNKNOWN      4

UINT WINAPI ValidateMode(DISPVALMODE FAR *lpValMode);

#endif /* NV_DRV16_VALMODE16_H */
