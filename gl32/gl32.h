/* SPDX-License-Identifier: MIT */
/*
 * gl32.h - nv50gl.dll, the OpenGL installable client driver (ICD) that
 * Windows 98's OPENGL32.DLL loads into an application
 * (docs/history/plans/opengl-plan.md 2.1, 4.1; docs/ddi/runtime.md 15a).
 *
 *   icd.c   the Drv* exports, pixel formats, windows and their drawables,
 *           the swap; the export frame and its log
 *   wgl.c   the WGL extensions' functions DrvGetProcAddress hands out
 *           (wglGetExtensionsStringARB/EXT, WGL_ARB_pixel_format's three)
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
 * sites in Windows 98 SE's OPENGL32.DLL agree, docs/ddi/runtime.md 15a). */
typedef ULONG DHGLRC;
typedef struct _GLCLTPROCTABLE *PGLCLTPROCTABLE;        /* { int cEntries; the entries in GLDISPATCHTABLE order } */
typedef VOID (APIENTRY *PFN_SETPROCTABLE)(PGLCLTPROCTABLE);

/* icd.c: the frame every export and every wgl.c function runs inside (a
 * fault is logged before Windows handles it; the critical section) and
 * its log line (the first four calls of each, then at powers of two; all
 * with GlLog) */
enum {
    E_VALIDATE, E_CALLBACKS, E_DESCRIBE, E_SETPF, E_CREATE, E_CREATELAYER, E_DELETE, E_SET, E_RELEASE, E_COPY,
    E_SHARE, E_GETPROC, E_SWAP, E_SWAPLAYER, E_DESCLAYER, E_SETLAYERPAL, E_GETLAYERPAL, E_REALIZELAYERPAL,
    E_WGL_EXTARB, E_WGL_EXTEXT, E_WGL_ATTRIBIV, E_WGL_ATTRIBFV, E_WGL_CHOOSE, E_N
};
struct icd_frame {
    struct icd_frame *prev;             /* the registration record at fs:[0] */
    void *handler;
    const char *name;
    DWORD w16;
    int say;
};
void icd_frame_in(struct icd_frame *f, int e, const char *name);
void icd_frame_out(struct icd_frame *f);
void icd_said(const struct icd_frame *f, int e, const char *fmt, ...);
#define ENTER(e, name) struct icd_frame fr; icd_frame_in(&fr, e, name)
#define LEAVE() icd_frame_out(&fr)
/* the call's line: "DrvX(...) -> ...", then which call, thread, lock */
#define SAY(e, ...) do { if (fr.say) icd_said(&fr, e, __VA_ARGS__); } while (0)

/* icd.c: the formats this desktop gets (gl/pf.c gl_pf_count at the
 * desktop's colour, the switch GlMsFormats), and that colour (0: none:
 * GlOff, no VxD, not 16 or 32 bpp); usable with no context current */
int  icd_pf_count(u32 *color);
int  icd_ms_formats(void);              /* GlMsFormats: 0 offers the plain formats only */

/* wgl.c: the WGL function `name` while gl/caps.c's row of it is in
 * force, else NULL (DrvGetProcAddress asks before gl/'s table) */
PROC wgl_proc(LPCSTR name);

/* vxd.c */
void glv_log(const char *fmt, ...);             /* one "gl: " line, wvsprintfA's formats */
int  glv_open(void);                            /* the VxD and what the ICD needs of it; 0, or why not (logged once) */
void glv_close(void);                           /* the handle, at FreeLibrary */
void glv_os(struct gl_os *os);                  /* the hooks for gl_drv_open */
int  glv_screen(struct nv50_screen *s);         /* SCREEN_GET; 0, or non-zero */
int  glv_scanout(struct nv50_scanout_status_out *st);    /* SCANOUT_STATUS; 0, or non-zero (no head to ask) */
void glv_game(void);                                    /* DllMain: the settings of this program alone, if it has any */
const struct nv50_settings *glv_settings(int now);      /* SETTINGS_GET, at most every 250 ms unless `now` */
u64  glv_time_us(void);                         /* microseconds, monotonic (QueryPerformanceCounter) */
DWORD glv_win16(void);                          /* the Win16 lock's count if this thread holds it, else 0 */

#endif
