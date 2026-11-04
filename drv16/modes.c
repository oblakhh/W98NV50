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
 * BIOS through drv16/vbe.c (DPMI); no FBHDA, no SVGA/QEMU/VBox paths. */

#include "nv50drv.h"
#include <string.h> /* _fmemset */

const struct vbe_mode *cur_mode = NULL;  /* the mode SetDisplayMode set */
static WORD cur_pitch;                  /* its pitch, possibly lengthened through 4F06 */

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

    if( !vbe_find( &vbe, wXRes, wYRes, wBpp ) )
        return( 0 );

    return( 1 );
}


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
 * If bFullSet is non-zero, then also reinitialize globals.
 * When re-establishing a previously set mode (e.g. coming
 * back from fullscreen), bFullSet will be zero.
 * NB: BPP won't change at runtime.
 */
static int SetDisplayMode( WORD wXRes, WORD wYRes, int bFullSet )
{
    dbg_printf( "SetDisplayMode: wXRes=%u wYRes=%u\n", wXRes, wYRes );

    /* Inform the VDD that the mode is about to change. */
    CallVDD( VDD_PRE_MODE_CHANGE );
    accel_sync();                       /* no GPU work in flight across the BIOS call */
    accel_ssb_discard();                /* off-screen VRAM is not ours across a mode set */
    accel_mode_changing();
    log_bar_regs( "before VBE" );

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
    }
    log_bar_regs( "after VBE" );

    if( bFullSet ) {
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
    if( !vbe.count || IsModeOK( wScrX, wScrY, wBpp ) ) return;
    for( pass = 0; pass < 2 && best == 0xFFFF; pass++ ) {
        for( i = 0; i < vbe.count; i++ ) {
            const struct vbe_mode *m = &vbe.modes[i];
            if( pass == 0 && m->bpp != wBpp ) continue;
            if( m->width > wScrX || m->height > wScrY || !IsModeOK( m->width, m->height, m->bpp ) ) continue;
            area = (DWORD)m->width * m->height;
            if( best == 0xFFFF || area > best_area ) { best = i; best_area = area; }
        }
    }
    if( best == 0xFFFF && IsModeOK( vbe.modes[0].width, vbe.modes[0].height, vbe.modes[0].bpp ) )
        best = 0;
    if( best == 0xFFFF ) {
        dbg_printf( "FallbackMode: %ux%ux%u not offered, and nothing to fall back to\n", wScrX, wScrY, wBpp );
        return;
    }
    dbg_printf( "FallbackMode: %ux%ux%u is not among the VBIOS's %u modes now; using %ux%ux%u\n", wScrX, wScrY,
                wBpp, vbe.count, vbe.modes[best].width, vbe.modes[best].height, vbe.modes[best].bpp );
    wScrX = vbe.modes[best].width;
    wScrY = vbe.modes[best].height;
    wBpp  = vbe.modes[best].bpp;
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

    if( !SetDisplayMode( wScrX, wScrY, 1 ) ) {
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
            if( !vbe.count ) {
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
    /* Nothing: the VDD/BIOS take the display back (text mode) themselves. */
}

#pragma code_seg( _TEXT );

/* Called by the VDD in order to restore the video state when switching back
 * to the system VM. Function is in locked memory (_TEXT segment).
 * NB: Must reload DS, but apparently need not save/restore DS.
 */
#pragma aux RestoreDesktopMode loadds;
void __far RestoreDesktopMode( void )
{
    dbg_printf( "RestoreDesktopMode: %ux%u, wBpp=%u\n", wScreenX, wScreenY, wBpp );

    /* Set the current desktop mode again. */
    SetDisplayMode( wScreenX, wScreenY, 0 );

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

