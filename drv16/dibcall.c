/*****************************************************************************

Copyright (c) 2022  Michal Necasek
              2023  Jaroslav Hensl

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

/* Modified for nvlegacy (drv16/FORKED.md): the display engine's hardware
 * cursor on the native path (hwcur.c, M8), the DIB engine's software cursor
 * otherwise; the gamma ramp DDI is in palette.c. */

/* This file defines the DDI ExtTextOut, which <windows.h> also declares as
 * the GDI API: rename the API's prototype while the header is read. */
#define ExtTextOut ExtTextOut_GDI_API
#define BitBlt BitBlt_GDI_API
#include "nv50drv.h"
#undef ExtTextOut
#undef BitBlt
#include <string.h>

/*
 * What's this all about? Most of the required exported driver functions can
 * be passed straight to the DIB Engine. The DIB Engine in some cases requires
 * an additional parameter.
 *
 * See the dibthunk.asm module for functions that can be handled easily. Note
 * that although the logic could be implemented in C, it can be done more
 * efficiently in assembly. Forwarders turn into simple jumps, and functions
 * with an extra parameter can be implemented with very small overhead, saving
 * stack space and extra copying.
 *
 * This module deals with the very few functions that need additional logic but
 * are not hardware specific.
 */

#pragma code_seg( _TEXT )

/* nvlegacy: the cursor entry points. With the hardware cursor (hwcur.c,
 * native path) MoveCursor writes the cursor channel's page and the DIB
 * engine only keeps the position (its shape is NULL); otherwise the three
 * wait for GPU work first (the DIB engine draws the cursor into the
 * framebuffer; accel.c). MoveCursor and CheckCursor run at interrupt time. */
void WINAPI __loadds MoveCursor(int absX, int absY)
{
    accel_cursor_move(absX, absY);
    if(wEnabled)
    {
        hwcur_move(absX, absY);
        DIB_MoveCursorExt(absX, absY, lpDriverPDevice);
    }
}

WORD WINAPI __loadds SetCursor_driver(LPVOID lpCursor)
{
    accel_cursor_shape(lpCursor);
    if(wEnabled)
    {
        /* the hardware takes it: the DIB engine's cursor goes (NULL), so it
         * draws nothing and its CURSOREXCLUDE brackets are no-ops */
        if(hwcur_set(lpCursor))
            DIB_SetCursorExt(NULL, lpDriverPDevice);
        else
            DIB_SetCursorExt(lpCursor, lpDriverPDevice);
        return 1;
    }
    return 0;
}

/* Exported as DISPLAY.104 */
void WINAPI __loadds CheckCursor( void )
{
    accel_cursor_check();
    if(wEnabled)
        DIB_CheckCursorExt(lpDriverPDevice);
}

/* SaveScreenBitmap (DDI ordinal 92, nvlegacy): USER saves the screen under
 * menus, tooltips and other CS_SAVEBITS windows; the GPU keeps it in
 * off-screen VRAM (accel.c). GDI calls it because GDIINFO has
 * RC_SAVEBITMAP (enable.c). */
WORD WINAPI __loadds SaveScreenBitmap( LPRECT lpRect, WORD wCommand )
{
    return( accel_save_screen( lpRect, wCommand ) );
}

/* BitBlt: the GPU takes fills and screen-to-screen copies it can do
 * (accel.c, drv16/design.md section 3); everything else goes to the DIB engine.
 * nvlegacy: replaces upstream's HWBLT stub (drv16/FORKED.md). */
BOOL WINAPI __loadds BitBlt( LPDIBENGINE lpDestDev, WORD wDestX, WORD wDestY, LPPDEVICE lpSrcDev,
                    WORD wSrcX, WORD wSrcY, WORD wXext, WORD wYext, DWORD dwRop3,
                    LPBRUSH lpPBrush, LPDRAWMODE lpDrawMode )
{
    accel_note_draw( lpDestDev );
    if( accel_bitblt( lpDestDev, wDestX, wDestY, (LPDIBENGINE)lpSrcDev, wSrcX, wSrcY, wXext, wYext,
                      dwRop3, lpPBrush, lpDrawMode ) )
        return( TRUE );
    return( DIB_BitBlt( lpDestDev, wDestX, wDestY, lpSrcDev, wSrcX, wSrcY, wXext, wYext, dwRop3, lpPBrush, lpDrawMode ) );
}

#ifndef ETO_GLYPH_INDEX
#define ETO_GLYPH_INDEX 0x0010
#endif

DWORD WINAPI __loadds ExtTextOut( LPDIBENGINE lpDestDev, WORD wDestXOrg, WORD wDestYOrg, LPRECT lpClipRect,
                                        LPSTR lpString, int wCount, LPFONTINFO lpFontInfo, LPDRAWMODE lpDrawMode,
                                        LPTEXTXFORM lpTextXForm, LPSHORT lpCharWidths, LPRECT lpOpaqueRect, WORD wOptions )
{
	accel_note_draw( lpDestDev );
	if( wCount > 0 )
		accel_note_text( lpDestDev, lpOpaqueRect != NULL && (wOptions & ETO_OPAQUE) );
	return DIB_ExtTextOut(lpDestDev, wDestXOrg, wDestYOrg, lpClipRect, lpString, wCount, lpFontInfo, lpDrawMode, lpTextXForm, lpCharWidths, lpOpaqueRect, wOptions);
}
