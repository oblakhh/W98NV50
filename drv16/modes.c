/*****************************************************************************

Copyright (c) 2022  Michal Necasek
              2023  Philip Kelley
              2023-2024 Jaroslav Hensl

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

*****************************************************************************/

/* Display driver mode management. */

/* Modified for W98NV50 (drv16/FORKED.md): modes come from the card's VBE
 * BIOS through drv16/vbe.c (DPMI) or, since modesetting M7, from
 * nv50core.vxd's native display path (MODE_LIST/MODE_SET; nv50drv.h);
 * no FBHDA, no SVGA/QEMU/VBox paths. */

#include "nv50drv.h"
#include <string.h> /* _fmemset */

const struct vbe_mode *cur_mode = NULL;  /* the mode SetDisplayMode set */
static WORD cur_pitch;                  /* its pitch, possibly lengthened through 4F06 */

/* The native display path (M7). native_modes mirrors the VxD's MODE_LIST
 * in vbe_state form (number = the table index, lfb_phys 0) so the mode
 * code is the same for both lists; modelist points at the one in use. */
static struct vbe_state native_modes;
const struct vbe_state *modelist = &vbe;
BOOL native_active = FALSE;
/* A native set failed and the VBE path took over: a DOS box's return and a
 * settings change ask the core again first (SDM_RETRY), until it answers
 * ERROR_NOT_SUPPORTED (native_final: a final give-up, or its retries
 * used; core/disp/design.md 16). */
static BOOL native_failed, native_final;
static WORD native_sets, native_releases, native_retries;

WORD wScreenX       = 0;
WORD wScreenY       = 0;
WORD wPDeviceFlags  = 0;

 WORD    wScreenPitchBytes = 0;  /* Current scanline pitch. */

/* On Entry:
 * EAX   = Function code (VDD_DRIVER_REGISTER)
 * EBX   = This VM's handle
 * ECX   = Size of all visible scanlines in bytes
 * EDX   = Zero to tell VDD to try virtualizing
 * ES:DI = Pointer to function called when switching
 *         back from fullscreen.
 *
 * On Return:
 * EAX   = Amount of video memory used by VDD in bytes,
 *         or function code if VDD call failed.
 */
extern DWORD CallVDDRegister( WORD Function, WORD wPitch, WORD wHeight, void _far *fRHR );
#pragma aux CallVDDRegister =       \
    ".386"                          \
    "movzx  eax, ax"                \
    "movzx  edx, dx"                \
    "mul    edx"                    \
    "mov    ecx, eax"               \
    "movzx  eax, bx"                \
    "movzx  ebx, OurVMHandle"       \
    "xor    edx, edx"               \
    "call   dword ptr VDDEntryPoint"\
    "mov    edx, eax"               \
    "shr    edx, 16"                \
    parm [bx] [ax] [dx] [es di];


#pragma code_seg( _INIT );

/* Take a mode descriptor and change it to be a valid
 * mode if it isn't already. Return zero if mode needed
 * fixing (wasn't valid).
 */
WORD FixModeInfo( LPMODEDESC lpMode )
{
    WORD    rc = 1; /* Assume valid mode. */

    /* First validate bits per pixel. */
    switch( lpMode->bpp ) {
    case 8:
    case 15:
    case 16:
    case 24:
    case 32:
        break;
    default:
        lpMode->bpp = 8;    /* Default to 8 bpp. */
        rc = 0;             /* Mode wasn't valid. */
    }

    /* Validate mode. If resolution is under 640x480 in
     * either direction, force 640x480.
     */
    if( lpMode->xRes < 640 || lpMode->yRes < 480 )
    {
        lpMode->xRes = 640; /* Force 640x480. */
        lpMode->yRes = 480;
        rc = 0;             /* Mode wasn't valid. */
    }

    return( rc );
}


/* Calculate pitch for a given horizontal resolution and bpp. */
WORD CalcPitch( WORD x, WORD bpp )
{
    WORD    wPitch;

    /* Valid BPP must be a multiple of 8 so it's simple. Unless we work at 15bpp */
    // wPitch = x * (bpp / 8);
    wPitch = x * ((bpp + 7) >> 3);

    /* Align to 32 bits. */
    wPitch = (wPitch + 3) & ~3;

    return( wPitch );
}


/* API 9: the native list's verdict for the primary screen (MODE_LIST's
 * NV50_MODEF_FITS for wPrimary); TRUE on the VBE path */
static struct nv50_mode_list_out native_list;   /* 2 KB: static, not on the stack */
static BOOL native_fits( WORD wXRes, WORD wYRes, WORD wBpp )
{
    WORD i;
    if( !native_active ) return TRUE;
    for( i = 0; i < native_list.count; i++ ) {
        const struct nv50_mode *m = &native_list.modes[i];
        if( m->width == wXRes && m->height == wYRes && m->bpp == wBpp ) return (m->flags & NV50_MODEF_FITS) ? TRUE : FALSE;
    }
    return FALSE;
}

/* Return non-zero if given mode is supported. */
static int IsModeOK( WORD wXRes, WORD wYRes, WORD wBpp )
{
    MODEDESC    mode;

    mode.bpp  = wBpp;
    mode.xRes = wXRes;
    mode.yRes = wYRes;

    /* If mode needed fixing, it's not valid. */
    if( !FixModeInfo( &mode ) )
        return( 0 );

    if( !vbe_find( modelist, wXRes, wYRes, wBpp ) )
        return( 0 );

    /* native: the primary screen must be able to take it (its EDID's
     * limits, or the no-EDID cap; docs/display-policy.md) */
    if( !native_fits( wXRes, wYRes, wBpp ) )
        return( 0 );

    return( 1 );
}


/* MODE_LIST for the primary port the next set applies (wPrimary): each
 * mode's verdict for that screen, the VxD writes its refresh rates for
 * Display Properties. FALSE when the VxD did not answer (the verdicts stay). */
static struct nv50_mode_list_in native_list_in;
BOOL native_verdicts( void )
{
    DWORD e;
    WORD i, fit = 0;
    if( !native_active ) return FALSE;
    native_list_in.primary = wPrimary;
    native_list_in.reserved = 0;
    e = nvvxd_call( NV50_IOCTL_MODE_LIST, &native_list_in, &native_list );
    if( e ) {
        dbg_printf( "native_verdicts: MODE_LIST %lu: the verdicts stay\n", e );
        return FALSE;
    }
    for( i = 0; i < native_list.count; i++ ) if( native_list.modes[i].flags & NV50_MODEF_FITS ) fit++;
    dbg_printf( "native_verdicts: primary port %u takes %u of %lu modes\n", wPrimary, fit, native_list.count );
    return TRUE;
}

/* DriverInit: MODE_LIST. The VxD probes (ROM, DCB, the ports' EDIDs) on
 * this call and answers ERROR_NOT_SUPPORTED when the native path is not
 * available. */
BOOL native_init( void )
{
    DWORD e;
    WORD i, n = 0;

    native_list_in.primary = wPrimary;
    native_list_in.reserved = 0;
    e = nvvxd_call( NV50_IOCTL_MODE_LIST, &native_list_in, &native_list );
    if( e || !native_list.count || !(native_list.modes[0].flags & NV50_MODEF_NATIVE) ) {
        dbg_printf( "native_init: MODE_LIST %lu, %lu modes, flags %lx: not native\n", e, native_list.count,
                    native_list.count ? native_list.modes[0].flags : 0ul );
        return FALSE;
    }
    for( i = 0; i < native_list.count && n < VBE_MAX_MODES; i++ ) {
        const struct nv50_mode *m = &native_list.modes[i];
        if( m->bpp != 8 && m->bpp != 16 && m->bpp != 32 ) continue;
        native_modes.modes[n].number = (WORD)m->id;
        native_modes.modes[n].width = (WORD)m->width;
        native_modes.modes[n].height = (WORD)m->height;
        native_modes.modes[n].bpp = (WORD)m->bpp;
        native_modes.modes[n].pitch = (WORD)m->pitch;
        native_modes.modes[n].lfb_phys = 0;
        n++;
    }
    native_modes.count = n;
    native_modes.version = 0;
    native_modes.total_memory = nvinfo.fb_gpu_size;
    modelist = &native_modes;
    native_active = TRUE;
    e = nvvxd_call( NV50_IOCTL_GET_INFO, NULL, &nvinfo );
    dbg_printf( "native_init: %u native modes (first %ux%ux%u pitch %u, %lu Hz, %s the primary); GET_INFO %lu: flags %lx "
                "disp state %lu, screens %lx\n", n, native_modes.modes[0].width, native_modes.modes[0].height,
                native_modes.modes[0].bpp, native_modes.modes[0].pitch, native_list.modes[0].refresh,
                (native_list.modes[0].flags & NV50_MODEF_FITS) ? "fits" : "does not fit", e, nvinfo.core_flags,
                nvinfo.disp_state, nvinfo.disp_screens );
    return TRUE;
}


/* The native mode set: MODE_SET with the display policy (API 9: the
 * refresh Display Properties chose, the primary port, the second screen,
 * each port's scaling); the pitch and the framebuffer's VRAM offset come
 * back from the VxD (a 256-byte multiple, so the 2D engine is happy; 1
 * MiB, above the VBIOS's VRAM). FALSE when the VxD refused (its log says
 * why; native_set_err has the Win32 code: ERROR_INVALID_DATA = the primary
 * screen cannot take the mode, nothing touched). */
static DWORD native_fb_offset;          /* MODE_SET's fb_offset, applied by SetDisplayMode (fb_rebase) */
static DWORD native_set_err;
/* the stored policy names a primary that cannot take the desktop mode
 * (NV50_ESCS_NEXTBOOT): the mode sets of this session keep the applied
 * one (a DOS box's return would otherwise fail over to VBE) */
static BOOL policy_deferred;
#define NV50_WIN32_RANGE    13ul        /* ERROR_INVALID_DATA: NV50_ERR_RANGE */
static BOOL native_set( const struct vbe_mode *m )
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    DWORD e;

    in.id = m->number;
    in.refresh = dwRefresh;
    in.flags = 0;
    in.primary = wPrimary;
    in.secondary = wSecondary;
    in.scale1 = wScale1;
    in.scale2 = wScale2;
    in.scale3 = wScale3;
    _fmemset( &out, 0, sizeof out );
    dbg_printf( "native_set: MODE_SET id %u (%ux%ux%u) refresh %lu primary %u secondary %u scaling %u/%u/%u ...\n", m->number,
                m->width, m->height, m->bpp, dwRefresh, wPrimary, wSecondary, wScale1, wScale2,
                wScale3 );
    e = nvvxd_call( NV50_IOCTL_MODE_SET, &in, &out );
    native_set_err = e;
    dbg_printf( "native_set: MODE_SET -> %lu: %lux%lux%lu pitch %lu at VRAM %lx; port %lu: picture %lux%lu on %lux%lu @ %lu Hz; "
                "second screen port %lu %lux%lu @ %lu Hz (why %lu) (set %u)\n", e, out.width, out.height, out.bpp, out.fb_pitch,
                out.fb_offset, out.primary, out.view_width, out.view_height, out.out_width, out.out_height, out.refresh,
                out.secondary, out.sec_width, out.sec_height, out.sec_refresh, out.sec_why, native_sets + 1 );
    if( e == NV50_WIN32_RANGE )
        dbg_printf( "native_set: the primary screen cannot take %ux%u (its limits): nothing was touched\n", m->width, m->height );
    if( e || out.fb_pitch == 0 ) return FALSE;
    /* the framebuffer's base (API 5): page aligned (the selector's base
     * and limit are page granular above 1 MB) and the screen inside the
     * window */
    if( (out.fb_offset & 0xFFFul) || (nvinfo.fb_gpu_size && out.fb_offset + out.fb_pitch * out.height > nvinfo.fb_gpu_size) ) {
        dbg_printf( "native_set: framebuffer at VRAM %lx (pitch %lu x %lu) does not fit the window of %lu KB\n", out.fb_offset,
                    out.fb_pitch, out.height, nvinfo.fb_gpu_size >> 10 );
        return FALSE;
    }
    native_sets++;
    cur_mode = m;
    cur_pitch = (WORD)out.fb_pitch;
    native_fb_offset = out.fb_offset;
    return TRUE;
}


/* The native display parked for the VBIOS (MODE_RELEASE, nv50drv.h):
 * before a full-screen DOS box's INT 10h (scrsw.c SwitchToBgnd) and
 * before Disable's text mode. In the _TEXT segment: SwitchToBgnd runs at
 * INT 2Fh time. */
#pragma code_seg( _TEXT )
void native_release( WORD reason )
{
    struct nv50_mode_release_in in;
    DWORD e;
    if( !native_active ) return;
    hwcur_mode_changing();              /* the cursor channel goes down with the release (M8) */
    in.reason = reason;
    in.policy = wReleasePolicy;
    dbg_printf( "native_release: reason %u policy %u (release %u) ...\n", reason, wReleasePolicy, native_releases + 1 );
    e = nvvxd_call( NV50_IOCTL_MODE_RELEASE, &in, NULL );
    dbg_printf( "native_release: MODE_RELEASE -> %lu\n", e );
    native_releases++;
    /* Not here: an INT 10h (mode 3) through DPMI from SwitchToBgnd
     * deadlocked Windows when the switch came from a DOS VM being
     * terminated after a fault (2026-11-08, the call never returned). */
}


/* SCREEN_SET (api.h, docs/history/plans/opengl-plan.md G4): the desktop and
 * whether the display shows it, for nv50gl.dll's swap, which writes into
 * the desktop without GDI. Not Windows' before every mode set
 * (SetDisplayMode), at SwitchToBgnd and at Disable; Windows' after every
 * set that succeeded, with the mode the display scans (cur_pitch: the
 * VBE path's line may be longer than the mode's) at the base GDI draws
 * at (fb_rebase). A failed set leaves it not Windows'. In _TEXT:
 * SwitchToBgnd runs at INT 2Fh time and RestoreDesktopMode when the VDD
 * calls it. A VxD from before answers ERROR_NOT_SUPPORTED: said once,
 * nothing else changes (no OpenGL driver works with it). */
#define NV50_WIN32_NOT_SUPPORTED 50ul
static WORD screen_reports, screen_unsupported;
void screen_report( BOOL windows )
{
    struct nv50_screen s;
    DWORD e;
    _fmemset( &s, 0, sizeof s );
    s.flags = windows ? NV50_SCREENF_FOREGROUND : 0;
    if( cur_mode ) {
        s.width = cur_mode->width;
        s.height = cur_mode->height;
        s.bpp = cur_mode->bpp;
        s.pitch = cur_pitch;
        s.fb_offset = dwFbOffset;
    }
    e = nvvxd_call( NV50_IOCTL_SCREEN_SET, &s, NULL );
    screen_reports++;
    if( e == NV50_WIN32_NOT_SUPPORTED ) {
        if( !screen_unsupported++ )
            dbg_printf( "screen: SCREEN_SET not served (a VxD from before): nothing reported\n" );
        return;
    }
    dbg_printf( "screen: %s, %lux%lux%lu pitch %lu at VRAM %lx (report %u) -> %lu\n", windows ? "Windows'" : "not Windows'",
                s.width, s.height, s.bpp, s.pitch, s.fb_offset, screen_reports, e );
}
#pragma code_seg( _INIT )


/* Clear the visible screen by setting it to all black (zeros).
 * JH: off-screen region to the right is not affected
 */
/* docs/architecture.md direction 3: does the VBIOS's mode set leave our BAR1/BAR3
 * VM setup (0x1708, 0x170c) and the PRAMIN window (0x1700) alone? Logged
 * around every VBE call while it is an open question. */
static void log_bar_regs( const char *when )
{
    static const DWORD regs[3] = { 0x001700ul, 0x001708ul, 0x00170cul };
    DWORD v[3];
    struct nv50_reg_in in;
    struct nv50_reg_out out;
    int i;
    for( i = 0; i < 3; i++ ) {
        in.offset = regs[i];
        in.value = 0;
        out.value = 0xFFFFFFFFul;
        nvvxd_call( NV50_IOCTL_REG_PEEK, &in, &out );
        v[i] = out.value;
    }
    dbg_printf( "SetDisplayMode: %s: 1700 %lx 1708 %lx 170c %lx\n", when, v[0], v[1], v[2] );
}

/* Black over the picture's memory before a native set of another mode:
 * MODE_SET clears nothing, and the picture before it would show in the new
 * mode's size and depth until GDI has painted. The screen selector starts at
 * that memory while a native mode is up. Not for a set that keeps GDI's
 * globals: nobody repaints after a settings change. Statics for the inline
 * assembly. 67h: EDI and ECX in 16-bit code. */
static WORD  clear_sel;
static DWORD clear_dwords;
static void clear_picture( const struct vbe_mode *m )
{
    DWORD bytes = (DWORD)m->pitch * m->height;
    if( !ScreenSelector || !native_sets || dwFbOffset != native_fb_offset ) return;
    if( bytes - 1 > GetSelectorLimit( ScreenSelector ) ) return;
    clear_sel = ScreenSelector;
    clear_dwords = bytes >> 2;
    _asm {
        push    es
        push    eax
        push    ecx
        push    edi
        mov     es, clear_sel
        mov     ecx, clear_dwords
        xor     edi, edi
        xor     eax, eax
        cld
        db      67h, 0F3h, 66h, 0ABh    ; rep stosd es:[edi]
        pop     edi
        pop     ecx
        pop     eax
        pop     es
    }
    dbg_printf( "clear_picture: %lu KB black for %ux%ux%u\n", bytes >> 10, m->width, m->height, m->bpp );
}

/* Set the currently configured mode (wXRes/wYRes) in hardware.
 * With SDM_FULL also reinitialize globals; when re-establishing a
 * previously set mode (e.g. coming back from fullscreen, or a settings
 * change), it is not given.
 * NB: BPP won't change at runtime.
 * W98NV50: a native set takes the driver's settings first (settings_get:
 * scaling, outputs) unless SDM_KEEP; SDM_NOFALLBACK returns 0 when the
 * native set fails instead of going on with the VBE path. SDM_RETRY: on
 * the VBE path after a failed native set, MODE_SET is asked first
 * (native_retry); SDM_VBEUP with it: the VBE mode is up and stays when
 * the core refuses without touching the engine (the settings escape).
 * SDM_PARTIAL: a VBE set the VBIOS refuses falls back to the largest
 * mode it still offers inside the desktop (vbe_partial; a DOS box's
 * return).
 */
#define SDM_FULL        1
#define SDM_KEEP        2
#define SDM_NOFALLBACK  4
#define SDM_RETRY       8
#define SDM_VBEUP       16
#define SDM_PARTIAL     32

/* SDM_RETRY: whether the native path may be asked again for this desktop.
 * The native table's pitch must be the one GDI draws with: after a
 * fallback mid-session it is (the VBE set asked 4F06 for it), after one at
 * the start it is the VBIOS's (800x600x32: 3200 against 3328). A full set
 * (SDM_FULL: PhysicalEnable) gives GDI the pitch of the mode it sets. */
static BOOL native_retry( WORD wXRes, WORD wYRes, int flags )
{
    const struct vbe_mode *m;
    if( native_active || !native_failed || native_final ) return FALSE;
    m = vbe_find( &native_modes, wXRes, wYRes, wBpp );
    if( !m ) {
        dbg_printf( "SetDisplayMode: %ux%ux%u is not a native mode: the VBE path stays\n", wXRes, wYRes, wBpp );
        return FALSE;
    }
    if( !(flags & SDM_FULL) && m->pitch != wScreenPitchBytes ) {
        dbg_printf( "SetDisplayMode: the native pitch of %ux%ux%u is %u, GDI draws with %u: the VBE path stays\n", wXRes,
                    wYRes, wBpp, m->pitch, wScreenPitchBytes );
        return FALSE;
    }
    return TRUE;
}

/* SDM_PARTIAL (D5, docs/hw/display.md "Mode sets"): the VBIOS refused
 * the desktop's mode (4F02h 014F) or no longer lists it, as it does in
 * the VM for everything above 800x600 after its second mode set since
 * the boot. Its list is read again and logged, and the largest mode it
 * still offers inside the desktop at GDI's depth is set; the caller's
 * 4F06h then gives it GDI's pitch, so the display shows the desktop's
 * top-left part instead of nothing until a restart. NULL when none fits
 * or that set fails too. The list is read into its own copy: `vbe` and
 * the pointers into it stay as they are. */
static struct vbe_state vbe_now;
static struct vbe_mode partial_mode, desk_mode;
static const struct vbe_mode *vbe_partial( WORD wXRes, WORD wYRes, WORD refused, WORD st )
{
    const struct vbe_mode *best = NULL;
    WORD i, st2;
    if( vbe_init( &vbe_now ) ) {
        dbg_printf( "SetDisplayMode: the VBIOS's list cannot be read again: no partial desktop\n" );
        return NULL;
    }
    for( i = 0; i < vbe_now.count; i++ ) {
        const struct vbe_mode *v = &vbe_now.modes[i];
        if( v->bpp != wBpp || v->width > wXRes || v->height > wYRes ) continue;
        if( v->width == wXRes && v->height == wYRes ) continue;      /* the one refused */
        if( !best || (DWORD)v->width * v->height > (DWORD)best->width * best->height ) best = v;
    }
    dbg_printf( "SetDisplayMode: the VBIOS's list now: %u LFB modes, the largest at %u bpp inside %ux%u %ux%u\n",
                vbe_now.count, wBpp, wXRes, wYRes, best ? best->width : 0, best ? best->height : 0 );
    if( !best ) return NULL;
    partial_mode = *best;
    st2 = vbe_set_mode( partial_mode.number, TRUE );
    dbg_printf( "SetDisplayMode: PARTIAL DESKTOP: the VBIOS refuses %ux%ux%u (mode %x -> %x): mode %x %ux%ux%u -> %x, the "
                "desktop's top-left part shows; a restart brings the whole desktop back\n", wXRes, wYRes, wBpp, refused, st,
                partial_mode.number, partial_mode.width, partial_mode.height, partial_mode.bpp, st2 );
    return st2 == 0x004F ? &partial_mode : NULL;
}

/* the last SetDisplayMode's VBE set, for the start report: the mode
 * (0: none tried, the desktop is not a VBE mode or the native set came up)
 * and the VBIOS's answer */
static WORD vbe_mode_tried, vbe_answer;

static int SetDisplayMode( WORD wXRes, WORD wYRes, int flags )
{
    BOOL retry = FALSE;
    dbg_printf( "SetDisplayMode: wXRes=%u wYRes=%u flags %x\n", wXRes, wYRes, flags );
    screen_report( FALSE );             /* nothing writes the desktop without GDI until the mode is up (G4) */

    /* Inform the VDD that the mode is about to change. */
    CallVDD( VDD_PRE_MODE_CHANGE );
    hwcur_mode_changing();              /* no cursor-page writes from the mouse interrupt meanwhile (M8) */
    accel_sync();                       /* no GPU work in flight across the BIOS call */
    accel_ssb_discard();                /* off-screen VRAM is not ours across a mode set */
    accel_mode_changing();
    vbe_mode_tried = 0;
    vbe_answer = 0;
    if( (flags & SDM_RETRY) && native_retry( wXRes, wYRes, flags ) ) {
        native_retries++;
        dbg_printf( "SetDisplayMode: the VBE path since a failed native set: MODE_SET is asked again (retry %u)\n",
                    native_retries );
        native_active = TRUE;
        modelist = &native_modes;
        retry = TRUE;
    }
    log_bar_regs( native_active ? "before MODE_SET" : "before VBE" );

    if( native_active ) {
        const struct vbe_mode *m = vbe_find( modelist, wXRes, wYRes, wBpp );
        if( !(flags & SDM_KEEP) && !policy_deferred )
            settings_get();             /* the display policy (T2, API 9) */
        if( m && (flags & SDM_FULL) )
            clear_picture( m );
        if( m && native_set( m ) ) {
            log_bar_regs( "after MODE_SET" );
            if( retry ) {
                native_failed = FALSE;
                dbg_printf( "SetDisplayMode: the native path is back for %ux%ux%u (retry %u)\n", wXRes, wYRes, wBpp,
                            native_retries );
            }
            goto mode_is_set;
        }
        if( retry && native_set_err == NV50_WIN32_NOT_SUPPORTED ) {
            /* the core refused before touching the engine: a final give-up
             * or its retries used; nv50.drv stops asking */
            native_final = TRUE;
            native_active = FALSE;
            modelist = &vbe;
            dbg_printf( "SetDisplayMode: the core keeps the native path off (MODE_SET %lu): the VBE path until Windows "
                        "restarts\n", native_set_err );
            if( flags & SDM_VBEUP )
                goto mode_is_set;       /* the VBE mode up is untouched */
        }
        if( native_active && m && (flags & SDM_NOFALLBACK) ) {
            dbg_printf( "SetDisplayMode: native set failed for %ux%ux%u; no fallback asked\n", wXRes, wYRes, wBpp );
            return( 0 );
        }
        /* The VxD refused or failed (and released the engine for us, with
         * the state it found handed back): the VBE path, loudly, until a
         * retry brings the native path back (SDM_RETRY). The debugcon log
         * and the VxD's COM1 log show what happened. */
        if( native_active ) {
            dbg_printf( "SetDisplayMode: NATIVE SET FAILED for %ux%ux%u (%s); falling back to the VBE path\n", wXRes,
                        wYRes, wBpp, m ? "MODE_SET error" : "not in the native list" );
            native_active = FALSE;
            native_failed = TRUE;
            modelist = &vbe;
        }
        if( !vbe_find( &vbe, wXRes, wYRes, wBpp ) && !(flags & SDM_PARTIAL) ) {
            dbg_printf( "SetDisplayMode: %ux%ux%u is not a VBE mode either\n", wXRes, wYRes, wBpp );
            return( 0 );
        }
    }

    {
        const struct vbe_mode *m = vbe_find( &vbe, wXRes, wYRes, wBpp );
        WORD st = 0xFFFF;
        if( !m && !(flags & SDM_PARTIAL) )
            return( 0 );
        /* Keep memory (VBE bit 15): the BIOS clears through the banked
         * 64 KB VGA window, which under passthrough is trapped write by
         * write (1600x1200x32 took about a minute, 2026-11-01); GDI
         * repaints the whole screen after a mode set anyway. */
        if( m ) {
            st = vbe_set_mode( m->number, TRUE );
            vbe_mode_tried = m->number;
            vbe_answer = st;
            dbg_printf( "SetDisplayMode: VBE mode %x -> %x, pitch %u\n", m->number, st, m->pitch );
        }
        if( st != 0x004F && (flags & SDM_PARTIAL) && (m = vbe_partial( wXRes, wYRes, m ? m->number : 0, st )) != NULL )
            st = 0x004F;
        if( st != 0x004F )
            return( 0 );
        cur_mode = m;
        cur_pitch = m->pitch;
        if( m == &partial_mode ) {
            /* the desktop is GDI's size: the screen report (G4) and the
             * pitch below follow it, the display shows its top-left part */
            desk_mode = *m;
            desk_mode.width = wXRes;
            desk_mode.height = wYRes;
            cur_mode = &desk_mode;
        }
        /* The GPU's 2D engine wants a pitch that is a multiple of 64
         * bytes (Mesa aligns linear surfaces so); the VBIOS gives 800x600x8
         * a pitch of 800, where the 2D self-test failed (2026-11-02). Ask
         * VBE for a longer logical scanline; the DIB engine takes whatever
         * pitch we report. */
        if( cur_pitch % 64 ) {
            WORD bytespp = (m->bpp + 7) / 8;
            WORD want = (WORD)((cur_pitch + 63) & ~63) / bytespp;
            WORD got = vbe_set_scanline( want );
            dbg_printf( "SetDisplayMode: pitch %u not a multiple of 64: 4F06 for %u pixels -> %u bytes\n",
                        cur_pitch, want, got );
            if( got >= cur_pitch && got % 64 == 0 )
                cur_pitch = got;
        }
        /* A set that keeps GDI's globals (a DOS box's return, a settings
         * change) must keep the pitch GDI draws with: after a native
         * mode it is the native table's (a 256-byte multiple, 3328 for
         * 800x600x32 where the VBIOS gives 3200), so ask VBE for it. */
        if( !(flags & SDM_FULL) && wScreenPitchBytes && cur_pitch != wScreenPitchBytes ) {
            WORD bytespp = (m->bpp + 7) / 8;
            WORD got = vbe_set_scanline( wScreenPitchBytes / bytespp );
            dbg_printf( "SetDisplayMode: GDI draws with pitch %u, VBE gave %u: 4F06 for %u pixels -> %u bytes%s\n",
                        wScreenPitchBytes, cur_pitch, wScreenPitchBytes / bytespp, got,
                        got == wScreenPitchBytes ? "" : " (MISMATCH: the desktop is skewed until the next mode change)" );
            if( got == wScreenPitchBytes )
                cur_pitch = got;
        }
    }
    log_bar_regs( "after VBE" );

mode_is_set:
    /* the framebuffer's base (API 5): the native set's offset, 0 after a
     * VBE set (also the fallback mid-session: the screen selector, the
     * 2D surface and DirectDraw's view move back to VRAM 0) */
    fb_rebase( native_active ? native_fb_offset : 0 );
    dd_fb_changed();
    hwcur_mode_set();                   /* the cursor page (native) and the kept shape back on (M8) */
    screen_report( TRUE );              /* the display shows the desktop in this mode (G4) */
    if( flags & SDM_FULL ) {
        wScreenX = cur_mode->width;
        wScreenY = cur_mode->height;
        wScreenPitchBytes = cur_pitch;


        wPDeviceFlags     = MINIDRIVER | VRAM | OFFSCREEN;
        if( wBpp == 16 ) {
            wPDeviceFlags |= FIVE6FIVE; /* Needed for 16bpp modes. */
        }

        /* Offscreen regions could be calculated here. We do not use those. */
    }
    return( 1 );
}


/* The VBIOS's mode list depends on what is attached when it runs: with a
 * DVI-to-HDMI capture card on the GTS 250 it offered 18 modes up to
 * 800x600 instead of 27 up to 1600x1200 (2026-11-04), and the registry's
 * 1024x768x32 then left Windows without a display. If the requested mode
 * is not offered, take the largest offered mode inside it, the same depth
 * first, then any depth; else the first one. Runs once the VBE list is
 * known and before GDI is told the screen size (Enable's GDIINFO). */
void FallbackMode( void )
{
    WORD i, pass, best = 0xFFFF;
    DWORD area, best_area = 0;
    if( native_active ) native_verdicts();      /* the primary may have changed (the tab, a restart) */
    if( !modelist->count || IsModeOK( wScrX, wScrY, wBpp ) ) return;
    /* The display policy (docs/display-policy.md "Fallback"): when the
     * primary screen cannot take the stored desktop mode (another monitor,
     * the other port), start in 640x480 at 60 Hz and let the user pick
     * again. The depth stays when 640x480 has it. */
    if( native_active && !IsModeOK( 640, 480, 8 ) && !IsModeOK( 640, 480, 16 ) && !IsModeOK( 640, 480, 32 ) ) {
        /* the primary takes no native mode at all (a digital screen whose
         * timings one TMDS link cannot carry): the VBIOS's modes, loudly */
        dbg_printf( "FallbackMode: the primary screen (port %u) takes no native mode: the VBE path\n", wPrimary );
        native_active = FALSE;
        modelist = &vbe;
        if( !modelist->count || IsModeOK( wScrX, wScrY, wBpp ) ) return;
    }
    if( native_active ) {
        WORD bpp = IsModeOK( 640, 480, wBpp ) ? wBpp : IsModeOK( 640, 480, 8 ) ? 8 : IsModeOK( 640, 480, 16 ) ? 16 : 32;
        dbg_printf( "FallbackMode: the primary screen (port %u) cannot take %ux%ux%u: 640x480x%u at 60 Hz, pick again\n",
                    wPrimary, wScrX, wScrY, wBpp, bpp );
        wScrX = 640;
        wScrY = 480;
        wBpp = bpp;
        dwRefresh = 60;
        return;
    }
    for( pass = 0; pass < 2 && best == 0xFFFF; pass++ ) {
        for( i = 0; i < modelist->count; i++ ) {
            const struct vbe_mode *m = &modelist->modes[i];
            if( pass == 0 && m->bpp != wBpp ) continue;
            if( m->width > wScrX || m->height > wScrY || !IsModeOK( m->width, m->height, m->bpp ) ) continue;
            area = (DWORD)m->width * m->height;
            if( best == 0xFFFF || area > best_area ) { best = i; best_area = area; }
        }
    }
    if( best == 0xFFFF && IsModeOK( modelist->modes[0].width, modelist->modes[0].height, modelist->modes[0].bpp ) )
        best = 0;
    if( best == 0xFFFF ) {
        dbg_printf( "FallbackMode: %ux%ux%u not offered, and nothing to fall back to\n", wScrX, wScrY, wBpp );
        return;
    }
    dbg_printf( "FallbackMode: %ux%ux%u is not among the %s %u modes now; using %ux%ux%u\n", wScrX, wScrY,
                wBpp, native_active ? "native table's" : "VBIOS's", modelist->count, modelist->modes[best].width,
                modelist->modes[best].height, modelist->modes[best].bpp );
    wScrX = modelist->modes[best].width;
    wScrY = modelist->modes[best].height;
    wBpp  = modelist->modes[best].bpp;
}


/* Forward declaration. */
void __far RestoreDesktopMode( void );

/* The start (the first PhysicalEnable that succeeds) is reported once:
 * "start: OK" with the mode, or "start: FAILED" with the reason for every
 * failed attempt before it (dbg_start_report: nv50core.vxd keeps the line
 * and the good start's mode in the registry, vxd/design.md 6). A live mode
 * change that fails (ReEnable) is Windows' to undo, not reported. */
static BOOL started;

static void start_failed( const char *why )
{
    if( started ) return;
    dbg_start_report( "FAILED Enable: %ux%ux%u: %s; the native set: %s (MODE_SET %lu); the VBE set: mode %x -> %x%s",
                      wScrX, wScrY, wBpp, why, native_failed ? "failed" : native_active ? "not reached" : "not used",
                      native_set_err, vbe_mode_tried, vbe_answer, vbe_mode_tried ? "" : " (none tried)" );
}

int PhysicalEnable( void )
{
    DWORD   dwRegRet;
    
    dbg_printf("PhysicalEnable: continue with %ux%u\n", wScrX, wScrY);
    if( wStartTest == 2 ) {
        dbg_printf( "PhysicalEnable: StartTest 2: Enable fails (TEST SWITCH)\n" );
        start_failed( "StartTest 2 (a test switch)" );
        return( 0 );
    }
    if( !IsModeOK( wScrX, wScrY, wBpp ) ) {
        /* Can't find mode, oopsie (FallbackMode found none either). */
        dbg_printf( "PhysicalEnable: Mode not valid! wScrX=%u wScrY=%u wBpp=%u\n", wScrX, wScrY, wBpp );
        start_failed( "not a mode of the list in use, nothing to fall back to" );
        return( 0 );
    }

    if( !SetDisplayMode( wScrX, wScrY, SDM_FULL ) ) {
        /* Every set of this size and depth before Enable fails
         * (drv16/design.md 5): SetDisplayMode tried the native set (the
         * core's ladder with its safe set) and the VBE set; after a give-up
         * B the core takes one more MODE_SET (its retry, SDM_RETRY,
         * core/disp/design.md 16). */
        if( !native_failed || native_final ) {
            dbg_printf( "PhysicalEnable: SetDisplayMode failed! wScrX=%u wScrY=%u wBpp=%u\n", wScrX, wScrY, wBpp );
            start_failed( "no mode set worked" );
            return( 0 );
        }
        dbg_printf( "PhysicalEnable: SetDisplayMode failed for %ux%ux%u: the native set once more\n", wScrX, wScrY, wBpp );
        if( !SetDisplayMode( wScrX, wScrY, SDM_FULL | SDM_RETRY ) ) {
            dbg_printf( "PhysicalEnable: SetDisplayMode failed! wScrX=%u wScrY=%u wBpp=%u\n", wScrX, wScrY, wBpp );
            start_failed( "no mode set worked" );
            return( 0 );
        }
    }
    if( !started ) {
        started = TRUE;
        dbg_start_report( "OK %ux%ux%u on the %s path", wScreenX, wScreenY, wBpp, native_active ? "native" : "VBE" );
    }
    
    dbg_printf( "PhysicalEnable: RestoreDesktopMode is at %WP\n", RestoreDesktopMode );
    dwRegRet = CallVDDRegister( VDD_DRIVER_REGISTER, wScreenPitchBytes, wScreenY, RestoreDesktopMode );
    if( dwRegRet != VDD_DRIVER_REGISTER ) {
        /* NB: It's not fatal if CallVDDRegister() fails. */
        /// @todo What can we do with the returned value?
    }
    
    /* Let the VDD know that the mode changed. */
    CallVDD( VDD_POST_MODE_CHANGE );
    CallVDD( VDD_SAVE_DRIVER_STATE );

    return( 1 );    /* All good. */
}


/* Check if the requested mode can be set. Return yes, no (with a reason),
 * or maybe.                                                           .
 * Must be exported by name, recommended ordinal 700.
 * NB: Can be called when the driver is not the current display driver.
 */
#pragma aux ValidateMode loadds;    /* __loadds not operational due to prototype in valmode.h */
UINT WINAPI __loadds ValidateMode( DISPVALMODE FAR *lpValMode )
{
    UINT        rc = VALMODE_YES;

    //dbg_printf( "ValidateMode: X=%u Y=%u bpp=%u\n", lpValMode->dvmXRes, lpValMode->dvmYRes, lpValMode->dvmBpp );
    do {
            if( !modelist->count ) {
                rc = VALMODE_NO_WRONGDRV;
                break;
            }
        /* native: the verdicts for the primary screen (they change only
         * with the primary port: the screens are probed once a boot); the
         * VxD writes its refresh rates for Display Properties with them */
        if( native_active && native_list_in.primary != wPrimary ) native_verdicts();
        if( !vbe_find( modelist, lpValMode->dvmXRes, lpValMode->dvmYRes, lpValMode->dvmBpp ) ) {
            rc = VALMODE_NO_NOMEM;
            break;
        }
        if( !IsModeOK( lpValMode->dvmXRes, lpValMode->dvmYRes, lpValMode->dvmBpp ) ) {
            rc = VALMODE_NO_UNKNOWN;    /* the primary screen cannot take it (display policy) */
        }
    } while( 0 );

    //dbg_printf( "ValidateMode: rc=%u\n", rc );
    return( rc );
}

void PhysicalDisable(void)
{
    /* VBE: nothing, the VDD/BIOS take the display back (text mode)
     * themselves. Native: the engine is parked first (Disable's INT 10h
     * mode 3 follows). Either way the desktop is gone (G4). */
    screen_report( FALSE );
    native_release( NV50_RELEASE_DISABLE );
}

#pragma code_seg( _TEXT );

/* Called by the VDD in order to restore the video state when switching back
 * to the system VM. Function is in locked memory (_TEXT segment).
 * NB: Must reload DS, but apparently need not save/restore DS.
 */
#pragma aux RestoreDesktopMode loadds;
void __far RestoreDesktopMode( void )
{
    dbg_printf( "RestoreDesktopMode: %ux%u, wBpp=%u, %s\n", wScreenX, wScreenY, wBpp, native_active ? "native" : "VBE" );

    /* Set the current desktop mode again (native: MODE_SET initialises
     * the engine again after the release; on failure the VBE path; after
     * a fallback the native path is asked again first). */
    if( !SetDisplayMode( wScreenX, wScreenY, SDM_RETRY | SDM_PARTIAL ) )
        dbg_printf( "RestoreDesktopMode: SET FAILED: the desktop may be dark\n" );

    /* Reprogram the DAC if relevant. */
    if( wBpp <= 8 ) {
        UINT    wPalCnt;

        switch( wBpp ) {
        case 8:
            wPalCnt = 256;
            break;
        case 4:
            wPalCnt = 16;
            break;
        default:
            wPalCnt = 2;
            break;
        }
        SetRAMDAC_far( 0, wPalCnt, lpColorTable );
    }

    /* Clear the busy flag. Quite important. */
    lpDriverPDevice->deFlags &= ~BUSY;

    /* Poke the VDD now that everything is restored. */
    CallVDD( VDD_SAVE_DRIVER_STATE );

    /* Is the GDI channel still good after the VBIOS had the screen? */
    accel_selftest();
}


/* NV50_ESC_SETTINGS (nv50drv.h, control.c): the tab changed the settings.
 * Read them again; when the display policy the native mode up was set
 * with (primary port, second screen, scaling) differs, set the same mode
 * again with the new one (the full set SetDisplayMode does after a DOS
 * box, the VDD told as at Enable). When the new primary cannot take the
 * desktop mode (NV50_ERR_RANGE, nothing touched) the old policy stays
 * applied and the new one stored: the next start applies it (in 640x480
 * if it must). If the set fails otherwise, the old values go back, into
 * the VxD too, and the mode is set with them: natively again when the
 * core refused the new values before touching the engine, else through
 * the VBE path (the core gave the path up), repainted. On the VBE path
 * after such a failure the native path is asked again first (SDM_RETRY,
 * the core's retries after give-up B). Not while the display is not ours
 * (a full-screen DOS box, Disable): the next set takes the new values
 * anyway. With the policy unchanged the screens are looked at again
 * (DISP_RESCAN) and the mode is set again all the same when they changed
 * and the second screen is on: the tab's answer to a screen plugged in
 * while Windows runs. In _TEXT like the rest of Control. */
LONG native_settings( void )
{
    WORD old_prim = wPrimary, old_sec = wSecondary, old_s1 = wScale1, old_s2 = wScale2, old_s3 = wScale3;
    DWORD raw_prim = nvsettings.primary, raw_sec = nvsettings.secondary, raw_s1 = nvsettings.scale1, raw_s2 = nvsettings.scale2;
    DWORD raw_s3 = nvsettings.scale3, e;
    LONG bits = 0;
    if( !settings_get() ) return -1;
    if( !native_active && native_failed && !native_final && wEnabled && cur_mode ) {
        /* the VBE path since a failed native set: the native path is asked
         * again with the policy (SDM_RETRY); the core's refusal leaves the
         * VBE mode up untouched (SDM_VBEUP). The base moves: repainted. */
        dbg_printf( "settings: the VBE path since a failed native set: MODE_SET is asked again for %ux%ux%u\n", wScreenX,
                    wScreenY, wBpp );
        if( !SetDisplayMode( wScreenX, wScreenY, SDM_KEEP | SDM_RETRY | SDM_VBEUP ) )
            dbg_printf( "settings: SET FAILED: the desktop may be dark\n" );
        CallVDD( VDD_POST_MODE_CHANGE );
        CallVDD( VDD_SAVE_DRIVER_STATE );
        if( wBpp == 8 && lpColorTable )
            SetRAMDAC_far( 0, 256, lpColorTable );
        accel_selftest();
        RepaintScreen();
        if( native_active ) {
            native_verdicts();
            policy_deferred = FALSE;
            dbg_printf( "settings: live on the native path again: primary port %u, second screen %u\n", wPrimary, wSecondary );
            return 1 + (bits | NV50_ESCS_RESET);
        }
    }
    if( !native_active ) {
        dbg_printf( "settings: the VBE path: the display policy does not apply\n" );
        return 1 + (bits | NV50_ESCS_NOTNATIVE);
    }
    if( wPrimary == old_prim && wSecondary == old_sec && wScale1 == old_s1 && wScale2 == old_s2 &&
        wScale3 == old_s3 ) {
        /* the same policy, but other screens than the mode up was set with
         * (DISP_RESCAN: one plugged in or pulled since) and a second screen
         * wanted: the same set as for a changed policy shows it or turns
         * its head off. An older VxD answers an error: as before. */
        static struct nv50_disp_rescan_out rs;
        rs.stale = 0;
        e = nvvxd_call( NV50_IOCTL_DISP_RESCAN, NULL, &rs );
        if( e || !rs.stale || !wSecondary || !wEnabled || !cur_mode ) {
            policy_deferred = FALSE;    /* what is stored is what is applied again */
            dbg_printf( "settings: the display policy as set: nothing to do for the display (rescan %lu, stale %lu)\n", e,
                        rs.stale );
            return 1 + bits;
        }
        dbg_printf( "settings: the screens changed (%lu now): the mode is set again for the second screen\n", rs.screens );
    }
    if( !wEnabled || !cur_mode ) {
        dbg_printf( "settings: the display policy for the next mode set (the display is not ours now)\n" );
        return 1 + bits;
    }
    dbg_printf( "settings: primary %u -> %u, second screen %u -> %u, scaling %u/%u/%u -> %u/%u/%u: %ux%ux%u set again\n", old_prim,
                wPrimary, old_sec, wSecondary, old_s1, old_s2, old_s3, wScale1, wScale2, wScale3, wScreenX, wScreenY,
                wBpp );
    if( SetDisplayMode( wScreenX, wScreenY, SDM_KEEP | SDM_NOFALLBACK ) ) {
        CallVDD( VDD_POST_MODE_CHANGE );
        CallVDD( VDD_SAVE_DRIVER_STATE );
        native_verdicts();              /* Display Properties' lists follow the new primary */
        policy_deferred = FALSE;
        dbg_printf( "settings: live: primary port %u, second screen %u\n", wPrimary, wSecondary );
        return 1 + (bits | NV50_ESCS_RESET);
    }
    CallVDD( VDD_POST_MODE_CHANGE );    /* the failed attempt's PRE */
    if( native_set_err == NV50_WIN32_RANGE ) {
        /* the new primary cannot take this desktop mode: stays stored for
         * the next start, the desktop keeps the old policy */
        dbg_printf( "settings: the new primary (port %u) cannot take %ux%ux%u: stored for the next start, the desktop stays on "
                    "port %u\n", wPrimary, wScreenX, wScreenY, wBpp, old_prim );
        policy_deferred = TRUE;
        wPrimary = old_prim;
        wSecondary = old_sec;
        wScale1 = old_s1;
        wScale2 = old_s2;
        wScale3 = old_s3;
        if( !SetDisplayMode( wScreenX, wScreenY, SDM_KEEP ) )
            dbg_printf( "settings: SET FAILED again: the desktop may be dark\n" );
        CallVDD( VDD_POST_MODE_CHANGE );
        CallVDD( VDD_SAVE_DRIVER_STATE );
        if( native_active ) return 1 + (bits | NV50_ESCS_NEXTBOOT);
    } else {
        /* the old values back, in the VxD too: the failing ones must not be
         * what the next mode set or the next boot takes */
        nvsettings.primary = raw_prim;
        nvsettings.secondary = raw_sec;
        nvsettings.scale1 = raw_s1;
        nvsettings.scale2 = raw_s2;
        nvsettings.scale3 = raw_s3;
        e = nvvxd_call( NV50_IOCTL_SETTINGS_SET, &nvsettings, &nvsettings );
        dbg_printf( "settings: the set with primary %u second screen %u scaling %u/%u/%u FAILED: back to the old values (stored: "
                    "SETTINGS_SET %lu, gen %lu)\n", wPrimary, wSecondary, wScale1, wScale2, wScale3, e, nvsettings.gen );
        wPrimary = old_prim;
        wSecondary = old_sec;
        wScale1 = old_s1;
        wScale2 = old_s2;
        wScale3 = old_s3;
        /* the core gave the path up (GET_INFO: FAILED): the VBE path at
         * once, since it would take another set now as a retry */
        if( !nvvxd_call( NV50_IOCTL_GET_INFO, NULL, &nvinfo ) && nvinfo.disp_state == NV50_DISPS_FAILED ) {
            dbg_printf( "settings: the core gave the native path up: the VBE path\n" );
            native_active = FALSE;
            native_failed = TRUE;
            modelist = &vbe;
        }
        if( !SetDisplayMode( wScreenX, wScreenY, SDM_KEEP ) )
            dbg_printf( "settings: SET FAILED again: the desktop may be dark\n" );
        CallVDD( VDD_POST_MODE_CHANGE );
        CallVDD( VDD_SAVE_DRIVER_STATE );
        if( native_active ) return -1;
    }
    /* the VBE fallback: another scanout base (VRAM 0) whose contents are
     * stale, its own DAC, the GPU's 2D on another surface; the pointer
     * comes back with USER's next SetCursor (the DIB engine has none) */
    dbg_printf( "settings: the desktop is on the VBE path until %s\n", native_final ? "Windows restarts" :
                "a DOS box's return or a settings change brings the native path back" );
    if( wBpp == 8 && lpColorTable )
        SetRAMDAC_far( 0, 256, lpColorTable );
    accel_selftest();
    RepaintScreen();
    return -2;
}
