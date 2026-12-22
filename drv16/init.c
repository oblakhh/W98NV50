/*****************************************************************************

Copyright (c) 2022  Michal Necasek
              2023  Philip Kelley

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

/* Display driver module initialization.
 *
 * Modified for W98NV50 (drv16/FORKED.md): nv50core.vxd instead of the
 * FBHDA VxD protocol, VBE modes read here (vbe.c), the framebuffer as a
 * selector over the VxD's BAR1 mapping, the code segment locked through a
 * far function pointer (not __segname("_TEXT"), which leaves a dangling
 * NE fixup with Open Watcom 2.0: docs/toolchain.md "16-bit NE fixups").
 */

#include "nv50drv.h"
#include "nv50core/version.h"

/* GlobalSmartPageLock is a semi-undocumented function. Not officially
 * documented but described in KB Article Q180586. */
UINT WINAPI GlobalSmartPageLock( HGLOBAL hglb );

WORD    wScrX       = 640;  /* Current X resolution. */
WORD    wScrY       = 480;  /* Current Y resolution. */
WORD    wDpi        = 96;   /* Current DPI setting. */
WORD    wBpp        = 8;    /* Current BPP setting. */
WORD    wPalettized = 0;    /* Non-zero if palettized. */
WORD    wFreqMin    = 0;    /* Frame refresh rate (Hz) */
WORD    wFreqMax    = 0;
WORD    wNativeDisplay = 1; /* SYSTEM.INI [display] NativeDisplay: 0 forces the VBE path (M7) */
WORD    wReleasePolicy = NV50_PARK_LEAVE;       /* DisplayRelease: 1 full, 2 leave (default: the VBIOS takes the running channel itself, docs/history/hardware-2026-12-13.md 2026-11-08), 3 fini */
WORD    wStartTest     = 0; /* SYSTEM.INI [display] StartTest, a test switch: 1 DriverInit fails, 2 Enable fails, 3 GET_INFO's API version counts as another */
/* The display policy the native sets apply (API 9, docs/display-policy.md;
 * settings_get): the primary port with two screens, the second screen
 * on/off, each port's scaling (digital screens) */
WORD    wPrimary       = 1;
WORD    wSecondary     = NV50_SECONDARY_OFF;
WORD    wScale1        = NV50_SCALE_CENTRE;
WORD    wScale2        = NV50_SCALE_CENTRE;
WORD    wScale3        = NV50_SCALE_CENTRE;
DWORD   dwRefresh      = 0;     /* the refresh Display Properties chose: Hz, 0 adapter default, NV50_REFRESH_OPTIMAL */

WORD    OurVMHandle   = 0;  /* The current VM's ID. */
DWORD   VDDEntryPoint = 0;  /* The VDD entry point. */

/* On Entry:
 * EAX    = Function code (VDD_GET_DISPLAY_CONFIG)
 * EBX    = This VM's handle
 * ECX    = Size of DISPLAYINFO structure
 * EDX    = Zero to tell VDD to try virtualizing
 * ES:EDI = Pointer to DISPLAYINFO structure to be
 *          filled
 *
 * On Return:
 * EAX    = Return code (0 = succeess, -1 = failed)
 */
extern DWORD CallVDDGetDispConf( WORD Function, WORD wDInfSize, LPVOID pDInf );
#pragma aux CallVDDGetDispConf =    \
    ".386"                          \
    "movzx  eax, ax"                \
    "movzx  ecx, cx"                \
    "movzx  ebx, OurVMHandle"       \
    "movzx  edi, di"                \
    "call   dword ptr VDDEntryPoint"\
    "mov    edx, eax"               \
    "shr    edx, 16"                \
    parm [ax] [cx] [es di] modify [bx];
/* phkelley:               ^^^^^^^^^^^
 * This was a bug in the upstream driver where bx was being trashed.
 */

#pragma code_seg( _INIT )

/* Read the display settings from SYSTEM.INI or Registry.
 */
void ReadDisplayConfig( void )
{
    WORD        wX, wY;
    UINT        bIgnoreRegistry;
    MODEDESC    mode;

    /* Get the DPI, default to 96. */
    wDpi = GetPrivateProfileInt( "display", "dpi", 96, "system.ini" );

    /* Get X and Y resolution. */
    wX = GetPrivateProfileInt( "display", "x_resolution", 0, "system.ini" );
    wY = GetPrivateProfileInt( "display", "y_resolution", 0, "system.ini" );

    /* Get the bits per pixel. */
    wBpp = GetPrivateProfileInt( "display", "bpp", 0, "system.ini" );

    /* Get refresh rate */
    wFreqMin = 0;
    wFreqMax = GetPrivateProfileInt( "display", "refreshRate", 0, "system.ini" );
    if(wFreqMax >= 0x8000) /* negative */
    {
    	wFreqMax = 0;
    }
    if(wFreqMax > 0)
    {
    	wFreqMin = wFreqMax-1;
    }

    /* the native display path's switches (nv50drv.h) */
    wNativeDisplay = GetPrivateProfileInt( "display", "NativeDisplay", 1, "system.ini" );
    wReleasePolicy = GetPrivateProfileInt( "display", "DisplayRelease", NV50_PARK_LEAVE, "system.ini" );
    /* out of range: the default, never FULL (our deactivation before the
     * VBIOS's INT 10h left the output dark at shutdown, docs/history/hardware-2026-12-13.md 2026-11-08) */
    if( wReleasePolicy < NV50_PARK_FULL || wReleasePolicy > NV50_PARK_FINI ) wReleasePolicy = NV50_PARK_LEAVE;
    /* the screens' policy (primary, second screen, scaling) is the driver's
     * settings (the tab, nvset: settings_get); API 9 dropped SYSTEM.INI's
     * ScalingMode and Outputs overrides */
    dbg_printf( "SYSTEM.INI: %ux%u %ubpp %udpi; NativeDisplay=%u DisplayRelease=%u\n", wX, wY, wBpp, wDpi, wNativeDisplay,
                wReleasePolicy );

    bIgnoreRegistry = GetPrivateProfileInt( "display", "IgnoreRegistry", 0, "system.ini" );

    if( !bIgnoreRegistry ) {
        DISPLAYINFO DispInfo;
        DWORD       dwRc;

        dwRc = CallVDDGetDispConf( VDD_GET_DISPLAY_CONFIG, sizeof( DispInfo ), &DispInfo );
        if( (dwRc != VDD_GET_DISPLAY_CONFIG) && !dwRc ) {
            /* Call succeeded, use the data. */
            wScrX = DispInfo.diXRes;
            wScrY = DispInfo.diYRes;
            wBpp = DispInfo.diBpp;

            dbg_printf( "Registry: %ux%u %ubpp %udpi\n", DispInfo.diXRes, DispInfo.diYRes, DispInfo.diBpp, DispInfo.diDPI );
            
            if((DispInfo.diInfoFlags & (MONITOR_INFO_NOT_VALID | MONITOR_INFO_DISABLED_BY_USER)) == 0)
            {
            	if((DispInfo.diInfoFlags & REFRESH_RATE_MAX_ONLY) != 0)
            	{
            		wFreqMax = DispInfo.diRefreshRateMax;
            		if(wFreqMax > 0)
            		{
            			wFreqMin = wFreqMax-1;
            		}
            	}
            	else
            	{
            		wFreqMax = DispInfo.diRefreshRateMax;
            		wFreqMin = DispInfo.diRefreshRateMin;
            	}
            }

            /* DPI might not be set, careful. */
            if( DispInfo.diDPI )
                wDpi = DispInfo.diDPI;
        } else {
            dbg_printf( "VDD_GET_DISPLAY_CONFIG failed, dwRc=%lX\n",dwRc );
        }
    }

    mode.xRes = wScrX;
    mode.yRes = wScrY;
    mode.bpp  = wBpp;
    
    /* the refresh for the native set (API 9): 0 the adapter's default,
     * "optimal" (a negative rate) the rate the primary's EDID prefers */
    dwRefresh = wFreqMax >= 0x8000 ? NV50_REFRESH_OPTIMAL : wFreqMax <= 1 ? 0 : wFreqMax;
    dbg_printf( "Entry: %ux%u, refresh %lu (DISPLAYINFO/SYSTEM.INI %u)\n", wScrX, wScrY, dwRefresh, wFreqMax );

    if( !FixModeInfo( &mode ) ) {
        /* Values were changed. */
        wScrX = mode.xRes;
        wScrY = mode.yRes;
        wBpp  = mode.bpp;
    }
    
    FallbackMode();     /* a mode change: the VBE list is known by now */
    dbg_printf( "After fix: %ux%u %u bpp\n", wScrX, wScrY, wBpp);

    /* For 8bpp, read the 'palettized' setting. Default to enabled. */
    if( wBpp == 8 )
        wPalettized = GetPrivateProfileInt( "display", "palettized", 1, "system.ini" );
    else
        wPalettized = 0;
}

#define VDD_ID      10  /* Virtual Display Driver ID. */
#define CONFIGMG_ID 51  /* Configuration Manager Driver ID. */

/* The driver's settings (api.h struct nv50_settings, nv50core.vxd keeps
 * them in HKLM\Software\W98NV50\nv50): the display policy for the
 * native mode set (API 9: the primary port, the second screen, each
 * port's scaling). Called at DriverInit, before every mode set
 * (SetDisplayMode) and by NV50_ESC_SETTINGS. The VxD has clamped them;
 * out-of-range values are clamped again here all the same. Logged when
 * something changed. FALSE when the VxD did not answer; the values stay. */
struct nv50_settings nvsettings;        /* the last SETTINGS_GET (not on the stack: SS != DS) */
BOOL settings_get( void )
{
    WORD prim, sec, s1, s2, s3;
    DWORD e = nvvxd_call( NV50_IOCTL_SETTINGS_GET, NULL, &nvsettings );
    static DWORD last_gen = 0xFFFFFFFFul;
    if( e ) {
        dbg_printf( "settings: SETTINGS_GET %lu: primary %u secondary %u scaling %u/%u/%u stay\n", e, wPrimary, wSecondary,
                    wScale1, wScale2, wScale3 );
        return FALSE;
    }
    prim = nvsettings.primary >= 1 && nvsettings.primary <= NV50_PORT_MAX ? (WORD)nvsettings.primary : 1;
    sec = nvsettings.secondary == NV50_SECONDARY_ON ? NV50_SECONDARY_ON : NV50_SECONDARY_OFF;
    s1 = (WORD)(nvsettings.scale1 > NV50_SCALE_ASPECT || !nvsettings.scale1 ? NV50_SCALE_CENTRE : nvsettings.scale1);
    s2 = (WORD)(nvsettings.scale2 > NV50_SCALE_ASPECT || !nvsettings.scale2 ? NV50_SCALE_CENTRE : nvsettings.scale2);
    s3 = (WORD)(nvsettings.scale3 > NV50_SCALE_ASPECT || !nvsettings.scale3 ? NV50_SCALE_CENTRE : nvsettings.scale3);
    if( nvsettings.gen != last_gen || prim != wPrimary || sec != wSecondary || s1 != wScale1 || s2 != wScale2 || s3 != wScale3 )
        dbg_printf( "settings: gen %lu: primary port %u, second screen %s, scaling port 1 %u port 2 %u port 3 %u (vsync %lu, fps 1/%lu)\n",
                    nvsettings.gen, prim, sec ? "on" : "off", s1, s2, s3, nvsettings.vsync, nvsettings.fps_div );
    last_gen = nvsettings.gen;
    wPrimary = prim;
    wSecondary = sec;
    wScale1 = s1;
    wScale2 = s2;
    wScale3 = s3;
    return TRUE;
}

/* Get Device API Entry Point. */
void __far *int_2F_GetEP( unsigned ax, unsigned bx );
#pragma aux int_2F_GetEP =  \
    "int    2Fh"            \
    parm [ax] [bx] value [es di];

/* Get "magic number" (current Virtual Machine ID) for VDD calls. */
WORD int_2F_GetVMID( unsigned ax );
#pragma aux int_2F_GetVMID =    \
    "int    2Fh"                \
    parm [ax] value [bx];

struct nv50_info nvinfo;            /* GET_INFO at DriverInit */
struct vbe_state vbe;               /* the card's VBE modes */
WORD   ScreenSelector = 0;          /* over the BAR1 mapping: VRAM 0, the VBE scanout */

/* A selector for the framebuffer: base = the VxD's linear mapping of BAR1
 * (ring-3 readable in every process), limit = what the largest VBE mode
 * needs, rounded to 64 KiB. DPMI 0000h/0007h/0008h, not KERNEL's
 * AllocSelector(0) + SetSelectorLimit: the limit is above 1 MB, which
 * needs a page-granular descriptor, and DPMI's set-limit makes one (the
 * KERNEL route gave the DIB engine a selector it faulted on, exception 0D
 * at the first drawing, 2026-11-01). Statics for the inline assembly. */
static WORD  dpmi_sel;
static DWORD dpmi_base, dpmi_limit;
static WORD  dpmi_fail;

WORD dpmi_selector(DWORD linear, DWORD bytes)
{
    if (bytes > 0x100000ul)          /* page-granular above 1 MB: limit's low 12 bits all ones */
        bytes = (bytes + 0xFFFul) & ~0xFFFul;
    dpmi_base = linear;
    dpmi_limit = bytes - 1;
    dpmi_sel = 0;
    dpmi_fail = 0;
    _asm {
        push    bx
        push    cx
        push    dx
        mov     ax, 0000h           ; allocate one LDT descriptor (data, r/w, present)
        mov     cx, 1
        int     31h
        jc      failed
        mov     dpmi_sel, ax
        mov     bx, ax
        mov     ax, 0007h           ; set segment base
        mov     cx, word ptr dpmi_base+2
        mov     dx, word ptr dpmi_base
        int     31h
        jc      failed
        mov     ax, 0008h           ; set segment limit
        mov     bx, dpmi_sel
        mov     cx, word ptr dpmi_limit+2
        mov     dx, word ptr dpmi_limit
        int     31h
        jnc     done
    failed:
        mov     dpmi_fail, 1
    done:
        pop     dx
        pop     cx
        pop     bx
    }
    if (dpmi_fail) {
        dbg_printf( "dpmi_selector: DPMI failed (selector %x)\n", dpmi_sel );
        return 0;
    }
    dbg_printf( "dpmi_selector: %x base %lx limit %lx (asked %lx)\n", dpmi_sel, GetSelectorBase( dpmi_sel ),
                GetSelectorLimit( dpmi_sel ), dpmi_limit );
    return dpmi_sel;
}


/* The framebuffer's VRAM offset (API 5): 0 on the VBE path, what MODE_SET
 * returned on the native one (1 MiB: the first 256 KB of VRAM are the
 * VBIOS's). The screen selector's base moves with it so deBitsOffset
 * stays 0 and the DIB engine, SaveScreenBitmap and the self-test keep
 * addressing the screen from 0; its limit is the rest of the scanout
 * window. Logged at every mode set: a dark screen with the picture at the
 * wrong base is read from here and the VxD's "MODE_SET -> ... at VRAM". */
DWORD dwFbOffset = 0;
static DWORD dwFbLimit = 0;             /* the selector's limit at DriverInit (bytes), over the whole window */

void fb_rebase( DWORD off )
{
    DWORD bytes = dwFbLimit;
    if( !ScreenSelector ) return;
    if( off > bytes ) off = 0;          /* never a base beyond the window */
    bytes -= off;
    if( bytes > 0x100000ul ) bytes = (bytes + 0xFFFul) & ~0xFFFul;
    dwFbOffset = off;
    SetSelectorBase( ScreenSelector, nvinfo.bar1_lin + off );
    SetSelectorLimit( ScreenSelector, bytes - 1 );
    dbg_printf( "framebuffer at VRAM offset %lx: selector %x base %lx limit %lx (BAR1 %lx, window %lu KB)\n", off,
                ScreenSelector, GetSelectorBase( ScreenSelector ), GetSelectorLimit( ScreenSelector ), nvinfo.bar1_lin,
                nvinfo.fb_gpu_size >> 10 );
}

/* This is a standard DLL entry point. Note that DS is already set
 * to point to this DLL's data segment on entry.
 */

#pragma aux DriverInit parm [cx] [di] [es si]

UINT FAR DriverInit( UINT cbHeap, UINT hModule, LPSTR lpCmdLine )
{
    void (__far *self)( void ) = (void (__far *)( void ))DriverInit;
    DWORD e, fb_bytes = 0;
    WORD i;

    dbg_printf( "DriverInit: ENTER\n" );

    /* Lock the code segment (selector of a function in it). */
    GlobalSmartPageLock( (HGLOBAL)((DWORD)self >> 16) );

    /* Query the entry point of the Virtual Display Device. */
    VDDEntryPoint = (DWORD)int_2F_GetEP( 0x1684, VDD_ID );

    /* Obtain the "magic number" needed for VDD calls. */
    OurVMHandle = int_2F_GetVMID( 0x1683 );

    dbg_printf( "DriverInit: nv50.drv " W98NV50_VERSION_STR ", VDDEntryPoint=%WP, OurVMHandle=%x\n", VDDEntryPoint, OurVMHandle );

    /* Read the display configuration before doing anything else. */
    ReadDisplayConfig();
    /* a failed start on purpose (docs/testing.md 2.3): every DriverInit or
     * Enable of the boot fails while the key is there; the test deletes it */
    wStartTest = GetPrivateProfileInt( "display", "StartTest", 0, "system.ini" );
    if( wStartTest )
        dbg_printf( "DriverInit: StartTest=%u in SYSTEM.INI: %s fails (TEST SWITCH)\n", wStartTest,
                    wStartTest == 1 ? "DriverInit" : wStartTest == 2 ? "Enable" :
                    wStartTest == 3 ? "GET_INFO's API version check" : "nothing (an unknown value)" );

    /* nv50core.vxd: loaded at boot as our minivdd (nv50.inf) */
    if( !nvvxd_connect() ) {
        dbg_printf( "DriverInit: nv50core.vxd not loaded (no API entry for id 4E35)\n" );
        dbg_start_report( "FAILED DriverInit: nv50core.vxd is not loaded" );
        return 0;
    }
    e = nvvxd_call( NV50_IOCTL_GET_INFO, NULL, &nvinfo );
    if( e || nvinfo.api_version != NV50CORE_API_VERSION || wStartTest == 3 || !nvinfo.chipset || !nvinfo.bar1_lin ) {
        dbg_printf( "DriverInit: GET_INFO %lu: api %lu (nv50.drv %u%s) chipset %lx bar1 %lx\n", e, nvinfo.api_version,
                    NV50CORE_API_VERSION, wStartTest == 3 ? ", StartTest 3: taken as another" : "", nvinfo.chipset,
                    nvinfo.bar1_lin );
        if( !e && nvinfo.api_version != NV50CORE_API_VERSION )
            dbg_start_report( "FAILED DriverInit: nv50core.vxd answers API %lu, nv50.drv is API %u: files of different builds",
                              nvinfo.api_version, NV50CORE_API_VERSION );
        else if( !e && wStartTest == 3 )
            dbg_start_report( "FAILED DriverInit: the API check (StartTest 3, a test switch: API %lu taken as another)",
                              nvinfo.api_version );
        else
            dbg_start_report( "FAILED DriverInit: GET_INFO %lu, chipset %lx, BAR1 at %lx", e, nvinfo.chipset, nvinfo.bar1_lin );
        return 0;
    }
    dbg_printf( "DriverInit: NV%lx, VRAM %lu MB, BAR1 %lu MB at %lx\n", nvinfo.chipset,
                (DWORD)(nvinfo.vram_size >> 20), nvinfo.bar1_size >> 20, nvinfo.bar1_lin );
    settings_get();                     /* the display policy; again at every mode set */

    /* The VBE list first (read-only INT 10h): the fallback when the native
     * path is off or fails. Then the native path (M7), which replaces the
     * list offered to GDI with the fixed desktop table. */
    if( vbe_init( &vbe ) ) {
        dbg_printf( "DriverInit: no VBE modes\n" );
        vbe.count = 0;
    }
    dbg_printf( "DriverInit: VBE %x, %u modes\n", vbe.version, vbe.count );
    if( wNativeDisplay ) {
        if( !native_init() )
            dbg_printf( "DriverInit: native display path not available (VxD log has why): VBE path\n" );
    } else {
        dbg_printf( "DriverInit: NativeDisplay=0 in SYSTEM.INI: VBE path forced\n" );
    }
    if( !modelist->count ) {
        dbg_printf( "DriverInit: no modes at all (no VBE list, no native path)\n" );
        dbg_start_report( "FAILED DriverInit: no modes at all (no VBE list, no native path)" );
        return 0;
    }
    for( i = 0; i < modelist->count; i++ ) {
        DWORD need = (DWORD)modelist->modes[i].pitch * modelist->modes[i].height;
        if( need > fb_bytes ) fb_bytes = need;
    }
    fb_bytes = (fb_bytes + 0xFFFFul) & ~0xFFFFul;
    /* the whole scanout window: the screen at the framebuffer's base
     * (fb_rebase at each mode set; 1 MiB native, 0 VBE) and the off-screen
     * rows below it (SaveScreenBitmap) */
    if( nvinfo.fb_gpu_size ) fb_bytes = nvinfo.fb_gpu_size;
    ScreenSelector = dpmi_selector( nvinfo.bar1_lin, fb_bytes );
    dwFbLimit = fb_bytes;
    dbg_printf( "DriverInit: %s list, %u modes, framebuffer selector %x (%lu KB window, base moves with the mode)\n",
                native_active ? "native" : "VBE", modelist->count, ScreenSelector, fb_bytes >> 10 );
    if( !ScreenSelector ) {
        dbg_start_report( "FAILED DriverInit: no selector for the framebuffer (%lu KB)", fb_bytes >> 10 );
        return 0;
    }
    FallbackMode();     /* before Enable tells GDI the screen size */
    if( wStartTest == 1 ) {
        dbg_printf( "DriverInit: StartTest 1: DriverInit fails at its end (TEST SWITCH)\n" );
        dbg_start_report( "FAILED DriverInit: StartTest 1 (a test switch)" );
        return 0;
    }
    return( 1 );    /* Success. */
}
