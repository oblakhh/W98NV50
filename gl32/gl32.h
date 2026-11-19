/* SPDX-License-Identifier: MIT */
/*
 * gl32.h - nv50gl.dll, the OpenGL installable client driver (ICD) that
 * Windows 98's OPENGL32.DLL loads into an application
 * (docs/history/plans/opengl-plan.md 2.1, 4.1; docs/ddi/runtime.md 15a).
 *
 *   icd.c   the Drv* exports, pixel formats, windows and their drawables,
 *           the swap
 *   vxd.c   gl/'s OS layer (gl/gl_os.h) over nv50core.vxd, the screen
 *           (SCREEN_GET), the display's raster (SCANOUT_STATUS), the
 *           driver's settings (SETTINGS_GET), the log
 *
 * The GL itself is gl/ behind gl/gl_drv.h. An ordinary DLL: private data
 * per process, no C runtime (hal32/crt.c gives the shader compiler its
 * few functions), kernel32, user32, gdi32 and advapi32 only.
 */
#ifndef NV50_GL32_H
#define NV50_GL32_H

#include <windows.h>
#include "nv50core/api.h"
#include "gl_drv.h"

/* The ICD interface's types (Mesa's gldrv.h, ReactOS's icd.h; the call
 * sites in Windows 98 SE's OPENGL32.DLL agree, runtime.md 15a). */
typedef ULONG DHGLRC;
typedef struct _GLCLTPROCTABLE *PGLCLTPROCTABLE;        /* { int cEntries; the entries in GLDISPATCHTABLE order } */
typedef VOID (APIENTRY *PFN_SETPROCTABLE)(PGLCLTPROCTABLE);

/* vxd.c */
void glv_log(const char *fmt, ...);             /* one "gl: " line, wvsprintfA's formats */
int  glv_open(void);                            /* the VxD and what the ICD needs of it; 0, or why not (logged once) */
void glv_close(void);                           /* the handle, at FreeLibrary */
void glv_os(struct gl_os *os);                  /* the hooks for gl_drv_open */
int  glv_screen(struct nv50_screen *s);         /* SCREEN_GET; 0, or non-zero */
int  glv_scanout(struct nv50_scanout_status_out *st);    /* SCANOUT_STATUS; 0, or non-zero (no head to ask) */
const struct nv50_settings *glv_settings(int now);      /* SETTINGS_GET, at most every 250 ms unless `now` */
u64  glv_time_us(void);                         /* microseconds, monotonic (QueryPerformanceCounter) */
DWORD glv_win16(void);                          /* the Win16 lock's count if this thread holds it, else 0 */

#endif
