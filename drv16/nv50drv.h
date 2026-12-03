/* SPDX-License-Identifier: MIT */
/*
 * nv50drv.h - state and functions shared by nv50.drv's sources.
 *
 * Written for nvlegacy in place of vmdisp9x's minidrv.h (drv16/FORKED.md);
 * the forked files use the same global names, so they are kept.
 */
#ifndef NV50_DRV16_NV50DRV_H
#define NV50_DRV16_NV50DRV_H

#include <windows.h>
#include "gdi16.h"
#include "dibeng16.h"
#include "valmode16.h"
#include "minivdd16.h"
#include "vbe.h"
#include "nvvxd.h"

#define DRV_VERSION         0x0400      /* the DDI version we implement: Windows 95/98 */

/* INT 2Fh AX values the VDD/kernel sends around DOS-box screen switches
 * (scrsw.c hooks INT 2Fh for them). */
#define STOP_IO_TRAP        0x4000
#define SCREEN_SWITCH_OUT   0x4001
#define SCREEN_SWITCH_IN    0x4002
#define ENTER_CRIT_REG      0x4003
#define EXIT_CRIT_REG       0x4004
#define START_IO_TRAP       0x4007

typedef struct {
    WORD xRes;
    WORD yRes;
    WORD bpp;
} MODEDESC, FAR *LPMODEDESC;

/* modes.c */
WORD FixModeInfo(LPMODEDESC lpMode);
WORD CalcPitch(WORD x, WORD bpp);
int  PhysicalEnable(void);
void PhysicalDisable(void);
void FAR RestoreDesktopMode(void);
extern struct vbe_state vbe;            /* VBE modes, filled by DriverInit */
extern const struct vbe_state *modelist; /* the modes offered: the native table (M7) or the VBE list */
void FallbackMode(void);                /* modes.c: an offered mode if the requested one is not */
extern const struct vbe_mode *cur_mode; /* the mode PhysicalEnable set */
extern WORD wScreenPitchBytes;
/* The native display path (docs/history/plans/modeset-plan.md M7):
 * nv50core.vxd sets the modes through the display engine when its probe finds
 * the ROM and a TMDS output (MODE_LIST), else the VBE path stays. The scaling
 * and the outputs of every native set are the driver's settings (SETTINGS_GET,
 * docs/history/plans/drivertab-plan.md T2: the tab, nvset; the VxD keeps them
 * in the registry). SYSTEM.INI [display]:
 *   NativeDisplay=0    force the VBE path (the safe-mode escape)
 *   DisplayRelease=1..3  how the engine is parked for a DOS box / Disable:
 *                      1 full (fini + hand EVO back), 2 leave, 3 fini
 *   ScalingMode=0..3   only when present: overrides the scaling setting
 *                      (none, centre, full, aspect)
 *   Outputs=0..3       only when present: overrides the output setting
 *                      (auto, TMDS, DAC, both)
 */
BOOL native_init(void);                 /* DriverInit: MODE_LIST; TRUE = the native list is in use */
void native_release(WORD reason);       /* before the VBIOS gets the display (DOS box, Disable); no-op on VBE */
void screen_report(BOOL windows);       /* SCREEN_SET: the desktop, and whether the display shows it (opengl-plan G4) */
extern BOOL native_active;              /* the native path sets the modes now */
extern WORD wNativeDisplay, wReleasePolicy;     /* SYSTEM.INI keys (init.c) */
extern WORD wStartTest;                 /* SYSTEM.INI StartTest, a test switch (init.c): 1 DriverInit fails, 2 Enable, 3 the API check */
extern WORD wPrimary, wSecondary;       /* the display policy the next native set applies (settings_get, API 9) */
extern WORD wScale1, wScale2;           /* each port's scaling (digital screens) */
extern DWORD dwRefresh;                 /* the refresh Display Properties chose (0, Hz, NV50_REFRESH_OPTIMAL) */
BOOL settings_get(void);                /* init.c: SETTINGS_GET into wPrimary .. wScale2; FALSE = no answer */
BOOL native_verdicts(void);             /* modes.c: MODE_LIST again for wPrimary (which modes fit the primary screen) */
extern struct nv50_settings nvsettings; /* init.c: what the last SETTINGS_GET answered (the VxD's raw values) */
LONG native_settings(void);             /* modes.c: NV50_ESC_SETTINGS (below) */
void RepaintScreen(void);               /* scrsw.c: USER repaints the screen (or later, when it asked so) */

/* hwcur.c: the hardware cursor on the native path (modesetting M8). While
 * hwcur_active the display engine shows the pointer: the DIB engine has no
 * cursor (SetCursor_driver gave it NULL), accel.c skips the CURSOREXCLUDE
 * brackets and the cursor waits, and MoveCursor writes the cursor
 * channel's user page at interrupt time (two far stores, no VxD call). */
extern BOOL hwcur_active;
BOOL hwcur_set(LPVOID lpCursor);        /* SetCursor: TRUE = the hardware has it (give the DIB engine NULL) */
void hwcur_move(int x, int y);          /* MoveCursor, interrupt time */
void hwcur_mode_changing(void);         /* before a mode set or release: stop writing the page */
void hwcur_mode_set(void);              /* after a mode set: the page from GET_INFO, the shape back on */

/* palette.c */
void FAR SetRAMDAC_far(UINT bStart, UINT bCount, RGBQUAD FAR *lpPal);

/* init.c */
void ReadDisplayConfig(void);
WORD dpmi_selector(DWORD linear, DWORD bytes);   /* data selector over a linear range, 0 on failure */
extern struct nv50_info nvinfo;         /* GET_INFO at DriverInit */
extern WORD  ScreenSelector;            /* selector over the BAR1 mapping, based at the framebuffer (fb_rebase) */
/* The framebuffer's VRAM offset (API 5: 0 on the VBE path, MODE_SET's
 * fb_offset on the native one). The screen selector is based there
 * (deBitsOffset stays 0); the 2D surface is at fb_gpu + dwFbOffset; the
 * DirectDraw block's fbFlat/fbWindow/fbOffset follow (dd_fb_changed). */
extern DWORD dwFbOffset;
void fb_rebase(DWORD off);              /* modes.c at every mode set; logs the base */
extern DWORD VDDEntryPoint;
extern WORD  OurVMHandle;

/* accel.c: the GDI channel (drv16/design.md section 3) */
BOOL accel_init(void);                  /* open the channel once the mode is set; FALSE = software only */
void accel_sync(void);                  /* wait until the GPU has finished what we gave it */
BOOL accel_fill(WORD x0, WORD y0, WORD x1, WORD y1, DWORD color);  /* solid rectangle on the screen */
BOOL accel_copy(WORD dx, WORD dy, WORD sx, WORD sy, WORD w, WORD h); /* screen to screen, may overlap */
BOOL accel_selftest(void);              /* fill + overlapping copies, read back; FALSE switches accel off */
/* GDI BitBlt; TRUE = the GPU drew it, FALSE = hand it to DIB_BitBlt. */
BOOL accel_bitblt(LPDIBENGINE dst, WORD dx, WORD dy, LPDIBENGINE src, WORD sx, WORD sy,
                  WORD w, WORD h, DWORD rop3, LPBRUSH brush, LPDRAWMODE dm);
void accel_note_text(LPDIBENGINE dst, BOOL opaque);  /* ExtTextOut statistics */
void accel_note_draw(LPDIBENGINE dst);   /* BitBlt/ExtTextOut onto the screen: dd_screen_drawn */
BOOL accel_enable(WORD on);             /* 0 off, 1 on, 0xFFFF ask; returns the previous setting */
void accel_cursor_move(int x, int y);   /* MoveCursor: wait for the GPU, note the position */
WORD accel_save_screen(LPRECT rc, WORD cmd);  /* SaveScreenBitmap: 0 save, 1 restore, 2 discard */
void accel_ssb_discard(void);           /* mode set, DOS box: the saved bits are gone */
void accel_mode_changing(void);         /* a new mode gets its own chance (self-test, pitch) */
void accel_cursor_shape(LPVOID shape);  /* SetCursor (NULL hides it) */
void accel_cursor_check(void);          /* CheckCursor */
void accel_set_seq_mirror(DWORD FAR *p);   /* also publish the GDI channel's last fence there */
DWORD accel_ctrl_flat(void);            /* GDI channel control area, flat; 0 without acceleration */

/* dd.c: the DirectDraw hand-off (Control DCICOMMAND); -1 = not ours */
LONG dd_command(LPVOID lpInput, LPVOID lpOutput);
void dd_mode_changed(void);             /* Enable: a mode was set, tell DirectDraw (SetInfo reset) */
void dd_fb_changed(void);               /* every mode set: the block's fbFlat/fbWindow/fbOffset from dwFbOffset */
BOOL dd_window_taken(void);             /* a DirectDraw flip chain uses the VBE window below the screen */
void dd_screen_drawn(void);             /* BitBlt/ExtTextOut onto the screen: counted while a flip chain exists */
/* The three accel_cursor_* run at interrupt time: they never call the VxD
 * and change no 32-bit register state (pb.h PB_RD32). */
/* Private escape: input one WORD as for accel_enable; returns 1 + the
 * previous setting (1 = was off, 2 = was on). tools/win98/gdibench. */
#define NV50_ESC_ACCEL      0x4E35
/* Private escape: returns 1 + the number of operations the GPU has drawn
 * (low 30 bits). tools/win98/gdibench check. */
#define NV50_ESC_COUNT      0x4E36
DWORD accel_count(void);
/* Private escape: writes the BitBlt statistics to the debug log. */
#define NV50_ESC_LOG        0x4E37
void accel_log(void);
/* Private escape: provoke a PGRAPH trap and wait past it (IRQ check);
 * returns 2 if acceleration survived, 1 if not. */
#define NV50_ESC_TRAP       0x4E38
BOOL accel_trap_test(void);
/* Private escape (research, tools/win98/dispprobe): VBE 4F07 display
 * start. In: WORD bl (0x00 set, 0x80 set in vertical retrace, 0x01 get),
 * x, y. Out (optional): WORD ax, x, y. Returns 1 + AX. */
#define NV50_ESC_DISPSTART  0x4E39
/* Private escape (docs/history/plans/drivertab-plan.md T2): the driver's
 * settings changed (the tab after SETTINGS_SET). No input, no output. nv50.drv
 * reads them again (settings_get) and, when the display policy (API 9:
 * primary port, second screen, scaling) differs from what the native mode
 * up has, sets the same mode again with it (the full mode set: no
 * view-only path). Returns 1 + NV50_ESCS_* bits, or on failure (the debug
 * log says why):
 *   -1  SETTINGS_GET failed; or the set with the new values failed and the
 *       mode is up again natively with the old ones
 *   -2  the set failed in the display engine and the core gave the path
 *       up: the desktop is on the VBE path until a DOS box's return or a
 *       settings change brings the native path back (the core's retries
 *       after give-up B, core/disp/design.md 16) or Windows restarts
 * After a failed set nv50.drv also stores the old values in the VxD again
 * (SETTINGS_SET), so the failing ones are not what the next boot or the
 * next mode set takes. One exception (NV50_ESCS_NEXTBOOT): the new
 * primary screen cannot take the desktop mode (MODE_SET NV50_ERR_RANGE,
 * nothing touched). The desktop stays as it is with the old values, the
 * new ones stay stored, and the next start applies them (in 640x480 at 60
 * Hz when that screen cannot take the stored mode). */
#define NV50_ESC_SETTINGS   0x4E3A
#define NV50_ESCS_RESET     0x01        /* the mode was set again with the new policy */
#define NV50_ESCS_INI_SCALE 0x02        /* API 8 (SYSTEM.INI ScalingMode overrode the scaling); never set since API 9 */
#define NV50_ESCS_INI_OUT   0x04        /* API 8 (SYSTEM.INI Outputs); never set since API 9 */
#define NV50_ESCS_NOTNATIVE 0x08        /* the VBE path: the policy does not apply */
#define NV50_ESCS_NEXTBOOT  0x10        /* API 9: the new primary cannot take the desktop mode: stored, applies at the next start */
/* The OpenGL ICD as OPENGL_GETINFO (control.c) names it: the value under
 * OpenGLDrivers that nv50.inf writes, and the number nv50gl.dll's
 * DrvValidateVersion expects (gl32/icd.c). */
#define NV50_GL_ICD_NAME        "NV50GL"
#define NV50_GL_DRIVER_VERSION  1
extern BOOL accel_busy;                 /* work submitted since the last accel_sync */

/* scrsw.c */
extern FARPROC RepaintFunc;
void HookInt2Fh(void);
void UnhookInt2Fh(void);

/* dbgprint.c (port 0xE9) */
#ifdef DBGPRINT
void dbg_printf(const char *s, ...);
void dbg_start_report(const char *s, ...);      /* "start: ...", kept by the VxD in the registry (drv16/design.md 13) */
#else
#define dbg_printf(...)
#define dbg_start_report(...)
#endif

extern LPDIBENGINE lpDriverPDevice;     /* the DIB engine PDevice we hand GDI */
extern WORD wPalettized;                /* non-zero in palettized (8 bpp) modes */
extern WORD wPDeviceFlags;              /* deFlags for the current mode */
extern WORD wDpi;
extern WORD wBpp;
extern WORD wScrX, wScrY;               /* configured resolution */
extern WORD wFreqMin, wFreqMax;         /* refresh request (VBE 3.0 CRTC later) */
extern WORD wScreenX, wScreenY;         /* current resolution */
extern WORD wEnabled;
extern RGBQUAD FAR *lpColorTable;

void int_2Fh(unsigned ax);
#pragma aux int_2Fh = "int 2Fh" parm [ax];

/* One VDD API call with EBX = our VM handle (VDD API, minivdd16.h codes). */
void CallVDD(unsigned fn);
#pragma aux CallVDD =               \
    "push   eax"                    \
    "push   ebx"                    \
    "movzx  eax, ax"                \
    "movzx  ebx, OurVMHandle"       \
    "call   dword ptr VDDEntryPoint"\
    "pop    ebx"                    \
    "pop    eax"                    \
    parm [ax];

#endif
