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

/* Modified for nvlegacy (drv16/FORKED.md): modes come from the card's VBE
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
static BOOL native_failed;              /* a native set failed: the VBE path from then on (logged) */
static WORD native_sets, native_releases;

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

    return( 1 );
}


/* DriverInit: MODE_LIST. The VxD probes (ROM, DCB, EDID) on this call and
 * answers ERROR_NOT_SUPPORTED when the native path is not available. */
static struct nv50_mode_list_out native_list;   /* 1.8 KB: static, not on the stack */
BOOL native_init( void )
{
    DWORD e;
    WORD i, n = 0;

    e = nvvxd_call( NV50_IOCTL_MODE_LIST, NULL, &native_list );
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
    dbg_printf( "native_init: %u native modes (first %ux%ux%u pitch %u, %lu Hz); GET_INFO %lu: flags %lx disp state %lu "
                "dcb %lu sink timing %lux%lu; outputs %lx (DAC dcb %lu, load detect %lx)\n", n, native_modes.modes[0].width,
                native_modes.modes[0].height, native_modes.modes[0].bpp, native_modes.modes[0].pitch, native_list.modes[0].refresh,
                e, nvinfo.core_flags, nvinfo.disp_state, nvinfo.disp_outp, nvinfo.disp_out_width, nvinfo.disp_out_height,
                nvinfo.disp_outputs, nvinfo.disp_dac_outp, nvinfo.disp_dac_load );
    return TRUE;
}


/* The native mode set: MODE_SET with the configured scaling; the pitch
 * and the framebuffer's VRAM offset come back from the VxD (a 256-byte
 * multiple, so the 2D engine is happy; 1 MiB, above the VBIOS's VRAM).
 * FALSE when the VxD refused (its log says why). */
static DWORD native_fb_offset;          /* MODE_SET's fb_offset, applied by SetDisplayMode (fb_rebase) */
static BOOL native_set( const struct vbe_mode *m )
{
    struct nv50_mode_set_in in;
    struct nv50_mode_set_out out;
    DWORD e;

    in.id = m->number;
    in.refresh = 0;
    in.scale = wScalingMode;
    in.flags = 0;
    in.outputs = wOutputs;              /* API 7: 0 auto, 1 TMDS, 2 DAC, 3 clone (SYSTEM.INI Outputs=) */
    _fmemset( &out, 0, sizeof out );
    dbg_printf( "native_set: MODE_SET id %u (%ux%ux%u) scale %u outputs %u ...\n", m->number, m->width, m->height, m->bpp,
                wScalingMode, wOutputs );
    e = nvvxd_call( NV50_IOCTL_MODE_SET, &in, &out );
    dbg_printf( "native_set: MODE_SET -> %lu: %lux%lux%lu pitch %lu at VRAM %lx, picture %lux%lu on %lux%lu, outputs %lx (set %u)\n", e,
                out.width, out.height, out.bpp, out.fb_pitch, out.fb_offset, out.view_width, out.view_height, out.out_width,
                out.out_height, out.outputs, native_sets + 1 );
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
#pragma code_seg( _INIT )


/* Clear the visible screen by setting it to all black (zeros).
 * JH: off-screen region to the right is not affected
 */
/* DESIGN.md direction 3: does the VBIOS's mode set leave our BAR1/BAR3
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

static void ClearVisibleScreen( void )
{
    /* VBE 4F02 without bit 15 has cleared the framebuffer already. */
}

/* Set the currently configured mode (wXRes/wYRes) in hardware.
 * With SDM_FULL also reinitialize globals; when re-establishing a
 * previously set mode (e.g. coming back from fullscreen, or a settings
 * change), it is not given.
 * NB: BPP won't change at runtime.
 * nvlegacy: a native set takes the driver's settings first (settings_get:
 * scaling, outputs) unless SDM_KEEP; SDM_NOFALLBACK returns 0 when the
 * native set fails instead of going on with the VBE path.
 */
#define SDM_FULL        1
#define SDM_KEEP        2
#define SDM_NOFALLBACK  4
static int SetDisplayMode( WORD wXRes, WORD wYRes, int flags )
{
    dbg_printf( "SetDisplayMode: wXRes=%u wYRes=%u flags %x\n", wXRes, wYRes, flags );

    /* Inform the VDD that the mode is about to change. */
    CallVDD( VDD_PRE_MODE_CHANGE );
    hwcur_mode_changing();              /* no cursor-page writes from the mouse interrupt meanwhile (M8) */
    accel_sync();                       /* no GPU work in flight across the BIOS call */
    accel_ssb_discard();                /* off-screen VRAM is not ours across a mode set */
    accel_mode_changing();
    log_bar_regs( native_active ? "before MODE_SET" : "before VBE" );

    if( native_active ) {
        const struct vbe_mode *m = vbe_find( modelist, wXRes, wYRes, wBpp );
        if( !(flags & SDM_KEEP) )
            settings_get();             /* scaling and outputs (T2) */
        if( m && native_set( m ) ) {
            log_bar_regs( "after MODE_SET" );
            goto mode_is_set;
        }
        if( m && (flags & SDM_NOFALLBACK) ) {
            dbg_printf( "SetDisplayMode: native set failed for %ux%ux%u; no fallback asked\n", wXRes, wYRes, wBpp );
            return( 0 );
        }
        /* The VxD refused or failed (and released the engine for us, with
         * the state it found handed back): the VBE path from now on,
         * loudly. Whether the VBIOS's 4F02 still works after our takeover
         * is the open hardware question of M7; the debugcon log and the
         * VxD's COM1 log show what happened. */
        dbg_printf( "SetDisplayMode: NATIVE SET FAILED for %ux%ux%u (%s); falling back to the VBE path\n", wXRes, wYRes,
                    wBpp, m ? "MODE_SET error" : "not in the native list" );
        native_active = FALSE;
        native_failed = TRUE;
        modelist = &vbe;
        if( !vbe_find( &vbe, wXRes, wYRes, wBpp ) ) {
            dbg_printf( "SetDisplayMode: %ux%ux%u is not a VBE mode either\n", wXRes, wYRes, wBpp );
            return( 0 );
        }
    }

    {
        const struct vbe_mode *m = vbe_find( &vbe, wXRes, wYRes, wBpp );
        WORD st;
        if( !m )
            return( 0 );
        /* Keep memory (VBE bit 15): the BIOS clears through the banked
         * 64 KB VGA window, which under passthrough is trapped write by
         * write (1600x1200x32 took about a minute, 2026-11-01); GDI
         * repaints the whole screen after a mode set anyway. */
        st = vbe_set_mode( m->number, TRUE );
        dbg_printf( "SetDisplayMode: VBE mode %x -> %x, pitch %u\n", m->number, st, m->pitch );
        if( st != 0x004F )
            return( 0 );
        cur_mode = m;
        cur_pitch = m->pitch;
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
    if( !modelist->count || IsModeOK( wScrX, wScrY, wBpp ) ) return;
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

int PhysicalEnable( void )
{
    DWORD   dwRegRet;
    
    dbg_printf("PhysicalEnable: continue with %ux%u\n", wScrX, wScrY);
    if( !IsModeOK( wScrX, wScrY, wBpp ) ) {
        /* Can't find mode, oopsie (FallbackMode found none either). */
        dbg_printf( "PhysicalEnable: Mode not valid! wScrX=%u wScrY=%u wBpp=%u\n", wScrX, wScrY, wBpp );
        return( 0 );
    }

    if( !SetDisplayMode( wScrX, wScrY, SDM_FULL ) ) {
        /* This is not good. */
        dbg_printf( "PhysicalEnable: SetDisplayMode failed! wScrX=%u wScrY=%u wBpp=%u\n", wScrX, wScrY, wBpp );
        return( 0 );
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

    ClearVisibleScreen();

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
        if( !IsModeOK( lpValMode->dvmXRes, lpValMode->dvmYRes, lpValMode->dvmBpp ) ) {
            rc = VALMODE_NO_NOMEM;
        }
    } while( 0 );

    //dbg_printf( "ValidateMode: rc=%u\n", rc );
    return( rc );
}

void PhysicalDisable(void)
{
    /* VBE: nothing, the VDD/BIOS take the display back (text mode)
     * themselves. Native: the engine is parked first (Disable's INT 10h
     * mode 3 follows). */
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
     * the engine again after the release; on failure the VBE path). */
    if( !SetDisplayMode( wScreenX, wScreenY, 0 ) )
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

    /* Is the GDI channel still good after the VBIOS had the screen? The
     * repaint that follows covers the test pixels. */
    accel_selftest();

    ClearVisibleScreen();
}


/* NV50_ESC_SETTINGS (nv50drv.h, control.c): the tab changed the settings.
 * Read them again; when the scaling or the outputs the native mode up was
 * set with differ, set the same mode again with the new ones (the full set
 * SetDisplayMode does after a DOS box, the VDD told as at Enable). If that
 * set fails, the old values go back, into the VxD too, and the mode is set
 * with them: natively again when the core refused the new pair before
 * touching the engine, else through the VBE path (the core refuses a
 * native set after an engine failure until Windows restarts), repainted.
 * Not while the display is not ours (a full-screen DOS box, Disable): the
 * next set takes the new values anyway. In _TEXT like the rest of
 * Control. */
LONG native_settings( void )
{
    WORD old_scale = wScalingMode, old_outputs = wOutputs;
    DWORD raw_scale = nvsettings.scale, raw_output = nvsettings.output, e;
    LONG bits = 0;
    if( !settings_get() ) return -1;
    if( wIniScale != NV50_INI_ABSENT ) bits |= NV50_ESCS_INI_SCALE;
    if( wIniOutputs != NV50_INI_ABSENT ) bits |= NV50_ESCS_INI_OUT;
    if( !native_active ) {
        dbg_printf( "settings: the VBE path: scale %u outputs %u do not apply\n", wScalingMode, wOutputs );
        return 1 + (bits | NV50_ESCS_NOTNATIVE);
    }
    if( wScalingMode == old_scale && wOutputs == old_outputs ) {
        dbg_printf( "settings: scale %u outputs %u as set: nothing to do for the display\n", wScalingMode, wOutputs );
        return 1 + bits;
    }
    if( !wEnabled || !cur_mode ) {
        dbg_printf( "settings: scale %u outputs %u for the next mode set (the display is not ours now)\n", wScalingMode,
                    wOutputs );
        return 1 + bits;
    }
    dbg_printf( "settings: scale %u -> %u, outputs %u -> %u: %ux%ux%u set again\n", old_scale, wScalingMode, old_outputs,
                wOutputs, wScreenX, wScreenY, wBpp );
    if( SetDisplayMode( wScreenX, wScreenY, SDM_KEEP | SDM_NOFALLBACK ) ) {
        CallVDD( VDD_POST_MODE_CHANGE );
        CallVDD( VDD_SAVE_DRIVER_STATE );
        dbg_printf( "settings: live: scale %u outputs %u\n", wScalingMode, wOutputs );
        return 1 + (bits | NV50_ESCS_RESET);
    }
    CallVDD( VDD_POST_MODE_CHANGE );    /* the failed attempt's PRE */
    /* the old pair back, in the VxD too: the failing one must not be what
     * the next mode set or the next boot takes */
    nvsettings.scale = raw_scale;
    nvsettings.output = raw_output;
    e = nvvxd_call( NV50_IOCTL_SETTINGS_SET, &nvsettings, &nvsettings );
    dbg_printf( "settings: the set with scale %u outputs %u FAILED: back to scale %u outputs %u (stored: SETTINGS_SET %lu, "
                "gen %lu)\n", wScalingMode, wOutputs, old_scale, old_outputs, e, nvsettings.gen );
    wScalingMode = old_scale;
    wOutputs = old_outputs;
    if( !SetDisplayMode( wScreenX, wScreenY, SDM_KEEP ) )
        dbg_printf( "settings: SET FAILED again: the desktop may be dark\n" );
    CallVDD( VDD_POST_MODE_CHANGE );
    CallVDD( VDD_SAVE_DRIVER_STATE );
    if( native_active ) return -1;
    /* the VBE fallback: another scanout base (VRAM 0) whose contents are
     * stale, its own DAC, the GPU's 2D on another surface; the pointer
     * comes back with USER's next SetCursor (the DIB engine has none) */
    dbg_printf( "settings: the desktop is on the VBE path until Windows restarts\n" );
    if( wBpp == 8 && lpColorTable )
        SetRAMDAC_far( 0, 256, lpColorTable );
    accel_selftest();
    RepaintScreen();
    return -2;
}
