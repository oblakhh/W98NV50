/*****************************************************************************

Copyright (c) 2022  Michal Necasek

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

/* Display driver palette (RAMDAC) functions.
 *
 * Modified for nvlegacy (drv16/FORKED.md): the VGA DAC ports directly
 * (DESIGN.md: "VBE 4F09 or the VGA DAC"); the card's VBE modes keep a
 * VGA-compatible 6-bit DAC.
 */

#include "nv50drv.h"
#include <conio.h>      /* For port I/O prototypes. */
#include <string.h>     /* _fmemcpy */

#define VGA_DAC_W_INDEX 0x3C8
#define VGA_DAC_DATA    0x3C9

#pragma code_seg( _TEXT )

/* Load the VGA DAC with values from color table: through nv50core.vxd
 * (PALETTE_SET, the display engine's mirror of the DAC) in one call. The
 * DAC ports are trapped in the system VM: 768 OUTs made a 256-entry
 * palette cost 8.4 ms (ddtest, 2026-11-02), too slow for DirectDraw
 * palette animation, which ends here (DDRAW16 calls SetPalette). The
 * ports stay the fallback until the VxD is there. */
static struct nv50_palette_set_in pal_in;
static void SetRAMDAC( UINT bStart, UINT bCount, RGBQUAD FAR *lpPal )
{
    UINT i;
    if( bStart < 256 && bCount <= 256 - bStart ) {
        pal_in.first = bStart;
        pal_in.count = bCount;
        for( i = 0; i < bCount; i++ )
            pal_in.rgb[i] = (DWORD)lpPal[bStart + i].rgbRed << 16 | (DWORD)lpPal[bStart + i].rgbGreen << 8 |
                            lpPal[bStart + i].rgbBlue;
        if( nvvxd_call( NV50_IOCTL_PALETTE_SET, &pal_in, NULL ) == 0 )
            return;
    }
    outp( VGA_DAC_W_INDEX, bStart );
    for( i = 0; i < bCount; i++ ) {
        outp( VGA_DAC_DATA, lpPal[bStart + i].rgbRed >> 2 );
        outp( VGA_DAC_DATA, lpPal[bStart + i].rgbGreen >> 2 );
        outp( VGA_DAC_DATA, lpPal[bStart + i].rgbBlue >> 2 );
    }
}

/* Allow calls from the _INIT segment. */
void __far SetRAMDAC_far( UINT bStart, UINT bCount, RGBQUAD FAR *lpPal )
{
    SetRAMDAC( bStart, bCount, lpPal );
}

UINT WINAPI __loadds SetPalette( UINT wStartIndex, UINT wNumEntries, LPVOID lpPalette )
{
    /* Let the DIB engine do what it can. */
    DIB_SetPaletteExt( wStartIndex, wNumEntries, lpPalette, lpDriverPDevice );

    if( !(lpDriverPDevice->deFlags & BUSY) )
        SetRAMDAC( wStartIndex, wNumEntries, lpColorTable );

    return( 0 );
}

/* GDI's gamma ramp DDI (ordinal 32, as vmdisp9x exports it; GDI calls it
 * when GDIINFO dpCaps1 has C1_GAMMA_RAMP, which Enable sets on the native
 * path): SetDeviceGammaRamp (fGetSet TRUE) and GetDeviceGammaRamp (FALSE)
 * with the ramp as WORD[3][256] (red, green, blue), the layout
 * DirectDraw's DDGAMMARAMP and Direct3D 8's D3DGAMMARAMP have too; on
 * Win9x IDirectDrawGammaControl and IDirect3DDevice8::SetGammaRamp are
 * expected to end here (hal32/README.md "Gamma"). The ramp goes to
 * nv50core.vxd (GAMMA_SET/GET, api.h), which loads it into the heads'
 * LUT. TRUE when the VxD took it (or answered). */
static struct nv50_gamma gamma_io;
static WORD gamma_logged;
BOOL WINAPI __loadds DDIGammaRamp( LPDIBENGINE lpDev, BOOL fGetSet, LPVOID lpGammaRamp )
{
    DWORD rc;
    (void)lpDev;
    if( !lpGammaRamp )
        return( FALSE );
    if( fGetSet ) {
        _fmemcpy( gamma_io.ramp, lpGammaRamp, sizeof( gamma_io.ramp ) );
        gamma_io.flags = 0;
        gamma_io.heads = 0;
        rc = nvvxd_call( NV50_IOCTL_GAMMA_SET, &gamma_io, NULL );
    } else {
        rc = nvvxd_call( NV50_IOCTL_GAMMA_GET, NULL, &gamma_io );
        if( rc == 0 )
            _fmemcpy( lpGammaRamp, gamma_io.ramp, sizeof( gamma_io.ramp ) );
    }
    if( gamma_logged < 8 ) {
        gamma_logged++;
        dbg_printf( "DDIGammaRamp: %s: VxD answer %lu\n", fGetSet ? "set" : "get", rc );
    }
    return( rc == 0 );
}
