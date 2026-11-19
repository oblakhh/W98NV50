/* SPDX-License-Identifier: MIT */
/*
 * hwcur.c - the hardware cursor (modesetting M8,
 * docs/history/plans/modeset-plan.md).
 *
 * On the native display path nv50core.vxd shows the pointer with the
 * display engine's cursor (api.h CURSOR_SET): SetCursor hands USER's
 * CURSORSHAPE to the VxD, which converts it (the AND/XOR model, inverting
 * pixels included) and shows it; the DIB engine's software cursor is
 * hidden (DIB_SetCursorExt(NULL)) while the hardware shows one, so the
 * CURSOREXCLUDE brackets and the cursor waits in accel.c have nothing to do
 * (hwcur_active). A shape the hardware cannot take (larger than 64x64, or
 * no cursor channel this session) goes to the DIB engine as before, for
 * that shape only. The VBE path (no native display) keeps the software
 * cursor throughout.
 *
 * MoveCursor runs at mouse-interrupt time: no VxD call from there. GET_INFO
 * maps the cursor channel's user page (curs_lin, BAR0 0x647000) and a DPMI
 * selector over it (made in normal context, at the mode set) lets a move
 * be two far stores: the point (the image's top-left, signed 16-bit: the
 * hot spot subtracted here, the engine's hot spot is 0) and UPDATE, after
 * a bounded wait for FREE >= 4 (the slots free after every UPDATE taken; on
 * the card FREE read 4 at every write, core/disp/curs.c). Nothing is
 * allocated, no lock is taken, and a mode set in progress has turned
 * hwcur_active off first (hwcur_mode_changing), so the page of a channel
 * being re-initialised is not written; a store that slips through raises
 * at worst the channel's error interrupt, which the VxD records.
 *
 * Positions: USER's MoveCursor coordinates are desktop pixels; the engine
 * composes the cursor before the scaler, so no mapping for a scaled mode.
 *
 * Two screens (API 9, the display policy's clone on two heads): each head
 * has its own cursor channel; GET_INFO curs_heads says how many pages to
 * write (head h's at curs_lin + h * 0x1000, BAR0 0x647000 and 0x648000),
 * and the selector covers them all. The same desktop position goes to
 * both: each head scales the desktop, cursor included, onto its own
 * timing.
 */
#include "nv50drv.h"
#include "pb.h"
#include <i86.h>
#include <string.h>     /* _fmemset */

/* The CURSORSHAPE header (DDK98), packed: 12 bytes, the masks follow. */
typedef struct {
    short xHotSpot, yHotSpot;
    short cx, cy;
    short cbWidth;
    BYTE  Planes;
    BYTE  BitsPixel;
} NV_CURSORSHAPE;

BOOL hwcur_active = FALSE;              /* the hardware shows the current shape */
static WORD curs_sel;                   /* DPMI selector over the cursor channels' user pages (8 KB) */
static DWORD curs_lin;                  /* the first one's linear address (GET_INFO curs_lin), 0 = no page */
static WORD curs_pages;                 /* pages to write: 1, 2 with a second screen (GET_INFO curs_heads) */
static BOOL shape_hw;                   /* the last SetCursor's verdict was HW (the VxD keeps the shape across mode sets) */
static int hot_x, hot_y;                /* the shape's hot spot */
static int last_x = -1, last_y = -1;    /* the last MoveCursor (hot spot position) */
static DWORD n_moves, n_sets, n_soft, n_free_waits, n_free_lost;

#pragma code_seg( _TEXT )

/* MoveCursor at interrupt time: two far stores through the selector. */
void hwcur_move( int x, int y )
{
    volatile BYTE PB_FAR *page;
    WORD n, h;
    last_x = x;
    last_y = y;
    if( !hwcur_active || !curs_sel ) return;
    for( h = 0; h < curs_pages; h++ ) {
        page = (volatile BYTE PB_FAR *)MK_FP( curs_sel, h * 0x1000u );
        for( n = 0; n < 2000; n++ ) {   /* FREE >= 4: at once normally (about 1 us a read) */
            if( (PB_RD32( page + NV50_CURS_FREE ) & 0x3F) >= 4 ) break;
            if( n == 0 ) n_free_waits++;
        }
        if( n == 2000 ) { n_free_lost++; continue; }
        PB_WR32( page + NV50_CURS_POINT, ((DWORD)(WORD)(x - hot_x)) | ((DWORD)(WORD)(y - hot_y) << 16) );
        PB_WR32( page + NV50_CURS_UPDATE, 0 );
    }
    n_moves++;
}

#pragma code_seg( _INIT )

/* SetCursor: the shape to the VxD. TRUE when the hardware shows it (or
 * nothing is to be shown: an empty shape), FALSE when the DIB engine must
 * draw it (also for NULL: then the DIB engine gets the NULL too). */
BOOL hwcur_set( LPVOID lpCursor )
{
    const NV_CURSORSHAPE FAR *cs = (const NV_CURSORSHAPE FAR *)lpCursor;
    struct nv50_cursor_set_in in;
    struct nv50_cursor_set_out out;
    DWORD e, bits;
    static int logged;

    if( !native_active || !curs_lin ) {
        hwcur_active = FALSE;
        return FALSE;
    }
    _fmemset( &in, 0, sizeof in );
    _fmemset( &out, 0, sizeof out );
    if( !cs ) {
        in.flags = NV50_CURSORF_HIDE;
    } else {
        if( cs->cx <= 0 || cs->cy <= 0 || cs->cbWidth <= 0 ) {
            hwcur_active = FALSE;
            return FALSE;
        }
        in.hot_x = (DWORD)(cs->xHotSpot < 0 ? 0 : cs->xHotSpot);
        in.hot_y = (DWORD)(cs->yHotSpot < 0 ? 0 : cs->yHotSpot);
        in.width = cs->cx;
        in.height = cs->cy;
        in.and_pitch = cs->cbWidth;
        in.xor_bpp = cs->BitsPixel;
        bits = (DWORD)cs->cbWidth * cs->cy;                                  /* the AND mask */
        if( cs->BitsPixel == 1 ) bits += (DWORD)cs->cbWidth * cs->cy;        /* a 1 bpp XOR mask */
        else bits += (((DWORD)cs->cx * cs->BitsPixel + 7) / 8) * cs->cy;     /* colour: packed rows (vmdisp9x's rule) */
        in.bits_size = bits;
        in.bits_lin = GetSelectorBase( FP_SEG( cs ) ) + FP_OFF( cs ) + sizeof( NV_CURSORSHAPE );
    }
    n_sets++;
    e = nvvxd_call( NV50_IOCTL_CURSOR_SET, &in, &out );
    if( e ) {
        if( logged < 8 ) { logged++; dbg_printf( "hwcur: CURSOR_SET -> %lu (mode %lu reason %lu): this shape in software\n", e, out.mode, out.reason ); }
        hwcur_active = FALSE;
        shape_hw = FALSE;
        n_soft++;
        return FALSE;
    }
    if( !cs ) {                         /* hidden: nothing to draw either way */
        hwcur_active = FALSE;
        shape_hw = FALSE;
        return FALSE;
    }
    if( out.mode == NV50_CURSOR_SOFT ) {
        if( logged < 8 ) { logged++; dbg_printf( "hwcur: shape %dx%d %u bpp not for the hardware (reason %lu): software\n", cs->cx, cs->cy, cs->BitsPixel, out.reason ); }
        hwcur_active = FALSE;
        shape_hw = FALSE;
        n_soft++;
        return FALSE;
    }
    hot_x = in.hot_x;
    hot_y = in.hot_y;
    shape_hw = TRUE;
    hwcur_active = TRUE;                /* from here MoveCursor writes the page */
    if( last_x >= 0 ) hwcur_move( last_x, last_y );     /* the position with the new hot spot */
    if( logged < 8 ) {
        logged++;
        dbg_printf( "hwcur: shape %dx%d hot %d,%d %u bpp -> %s (comp %lu, %lux%lu)\n", cs->cx, cs->cy, hot_x, hot_y, cs->BitsPixel,
                    out.mode == NV50_CURSOR_HW ? "hardware" : "empty", out.comp, out.size, out.size );
    }
    return TRUE;
}

/* Before a mode set or a release: the page may go away or belong to a
 * channel being re-initialised; MoveCursor goes to the DIB engine's
 * bookkeeping only until hwcur_mode_set. */
void hwcur_mode_changing( void )
{
    hwcur_active = FALSE;
}

/* After a mode set: GET_INFO's curs_lin (0 on the VBE path, after a
 * release, or when the cursor channel did not come up) into the selector;
 * the VxD has shown the kept shape again with the mode, so a HW shape is
 * active again and its position re-sent. */
void hwcur_mode_set( void )
{
    DWORD e = nvvxd_call( NV50_IOCTL_GET_INFO, NULL, &nvinfo );
    DWORD lin = e ? 0 : nvinfo.curs_lin;
    WORD pages = (WORD)(e || !lin ? 0 : nvinfo.curs_heads > 2 ? 2 : nvinfo.curs_heads ? nvinfo.curs_heads : 1);
    if( lin != curs_lin || pages != curs_pages ) {
        curs_lin = lin;
        curs_pages = 0;                 /* no writes while the selector moves */
        if( lin ) {
            if( !curs_sel ) curs_sel = dpmi_selector( lin, 0x2000 );    /* both heads' pages, whatever is up */
            else SetSelectorBase( curs_sel, lin );
        }
        curs_pages = pages;
        dbg_printf( "hwcur: cursor page(s) at %lx: %u (selector %x)\n", lin, curs_pages, curs_sel );
    }
    if( curs_lin && curs_sel && shape_hw ) {
        hwcur_active = TRUE;
        if( last_x >= 0 ) hwcur_move( last_x, last_y );
    } else {
        hwcur_active = FALSE;
    }
    dbg_printf( "hwcur: after the mode set: %s (%lu sets, %lu software, %lu moves, %lu waited for FREE, %lu lost)\n",
                hwcur_active ? "hardware cursor on" : curs_lin ? "no shape yet" : "no cursor page (software cursor)", n_sets,
                n_soft, n_moves, n_free_waits, n_free_lost );
}
