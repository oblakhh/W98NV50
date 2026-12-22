/*
 * ddhandoff9x.h - the Windows 9x 16-bit display driver -> DirectDraw
 * hand-off: DCICOMMAND escape sub-codes and the plain structures passed
 * through them.
 *
 * Part of W98NV50 (MIT license). Independently written; references in
 * hal32/ddi/SOURCES.md.
 *
 * This header deliberately uses only DWORD and char members and C block
 * comments, and does not depend on the rest of hal32/ddi, so that the
 * 16-bit display driver (drv16, Open Watcom) can share it. On both sides
 * every member is 4-byte or byte sized, so the layout is identical in a
 * 16-bit large-model and a 32-bit flat build as long as the 16-bit side
 * packs to at least 2 (sizes are asserted in hal32/ddi/tests/layout.c for
 * the 32-bit side).
 *
 * How the hand-off works (as implemented by vmdisp9x control.c/dddrv.c,
 * which is known to work with the 9x runtimes):
 *
 *  1. ddraw.dll asks the display driver's Control() entry with
 *     QUERYESCSUPPORT for DCICOMMAND; the driver answers DD_HAL_VERSION.
 *  2. ddraw sends Control(DCICOMMAND) with a DCICMD whose dwVersion is
 *     DD_VERSION and dwCommand one of the DD* sub-codes below:
 *       DDVERSIONINFO        out: DDVERSIONDATA (runtime tells / asks version)
 *       DDNEWCALLBACKFNS     dwParam1 = 16:16 pointer to DDHALDDRAWFNS
 *                            (DDHAL_SetInfo, VidMemAlloc, VidMemFree in
 *                            DDRAW16.DLL, all 16:16); the driver keeps
 *                            lpSetInfo (observed 2026-11-02, docs/ddi/runtime.md section 2)
 *       DDGET32BITDRIVERNAME out: DD32BITDRIVERDATA naming the 32-bit HAL
 *                            DLL, its init entry point and a context DWORD
 *       DDCREATEDRIVEROBJECT driver builds DDHALINFO and calls
 *                            DDHAL_SetInfo(&halinfo, reset); out: DWORD
 *                            (vmdisp9x returns its hInstance there)
 *  3. ddraw loads the named 32-bit DLL and calls its entry point
 *     (LPDD32BITDRIVERINIT) with dwContext.
 * Any other DCICMD.dwVersion means a classic DCI request (DCI_VERSION).
 */
#ifndef NV_DDHANDOFF9X_H
#define NV_DDHANDOFF9X_H

/* Escape number for Control(): DCICOMMAND (0x0C03). */
#ifndef DCICOMMAND
#define DCICOMMAND              3075
#endif
#ifndef QUERYESCSUPPORT
#define QUERYESCSUPPORT         8
#endif

/* DCICMD.dwVersion for DirectDraw requests, and the value returned from
 * QUERYESCSUPPORT(DCICOMMAND). */
#define DD_VERSION              0x00000200UL
#define DD_HAL_VERSION          0x0100
/* Classic DCI requests carry this version instead. */
#ifndef DCI_VERSION
#define DCI_VERSION             0x0100
#endif

/* DCICMD.dwCommand values for DirectDraw. */
#define DDCREATEDRIVEROBJECT    10
#define DDGET32BITDRIVERNAME    11
#define DDNEWCALLBACKFNS        12
#define DDVERSIONINFO           13

/* DD_RUNTIME_VERSION as defined by the DX9 DDK headers: 0x0902 (ReactOS,
 * windows-rs and the SDK text agree; DX7-era headers and vmdisp9x say
 * 0x0700). Each runtime reports its own version in DDVERSIONDATA and
 * D3DGDI2_TYPE_DXVERSION; the 9x DX9.0c runtime passes 0x802 there for DX8
 * applications and sends none for DX7 ones (docs/ddi/questions-settled.md 1). */
#define DD_RUNTIME_VERSION      0x00000902UL

/* Not a valid mode index. */
#define DDUNSUPPORTEDMODE       ((DWORD)-1)

/* Maximum length of a display device name (MAX_DRIVER_NAME in the DDK). */
#ifndef CCHDEVICENAME
#define CCHDEVICENAME           32
#endif
#define MAX_DRIVER_NAME         CCHDEVICENAME

/* Names of the runtime DLLs the 16-bit driver talks to. */
#define DDHAL_DRIVER_DLLNAME    "DDRAW16.DLL"
#define DDHAL_APP_DLLNAME       "DDRAW.DLL"

#if defined(_WIN32) && !defined(__WATCOMC__)
/* 32-bit side: DCICMD comes from the toolchain's <dciddi.h> (same layout),
 * so the HAL can include <dciddi.h> itself without a redefinition. */
#include <windows.h>
#include <dciddi.h>
#elif !defined(_INC_DCIDDI)
/* 16-bit side: request block of DCICOMMAND (dciddi.h in the DDK). */
typedef struct _DCICMD {
    DWORD dwCommand;
    DWORD dwParam1;
    DWORD dwParam2;
    DWORD dwVersion;
    DWORD dwReserved;
} DCICMD;
#endif

/* DDGET32BITDRIVERNAME reply. */
typedef struct _DD32BITDRIVERDATA {
    char  szName[260];          /* 32-bit HAL DLL (file name or path) */
    char  szEntryPoint[64];     /* exported init function in that DLL */
    DWORD dwContext;            /* passed to the init function */
} DD32BITDRIVERDATA;

/* DDVERSIONINFO reply. */
typedef struct _DDVERSIONDATA {
    DWORD dwHALVersion;         /* DirectDraw version the HAL was built for */
    DWORD dwReserved1;
    DWORD dwReserved2;
} DDVERSIONDATA;

#endif /* NV_DDHANDOFF9X_H */
