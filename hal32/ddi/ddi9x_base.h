/*
 * ddi9x_base.h - common base for the nv50hal.dll DDI headers.
 *
 * Part of nvlegacy (MIT license, see LICENSE at the repository root).
 * Independently written; see hal32/ddi/SOURCES.md for the references
 * each declaration was checked against.
 *
 * The DDI headers in this directory describe the Windows 9x DirectDraw and
 * Direct3D driver interface as seen by a 32-bit HAL DLL under the DirectX
 * 9.0c runtime. They are built on top of the MinGW-w64 public DirectX
 * headers, using the "DirectX 9 type world":
 *
 *   <windows.h> <ddraw.h> <d3d9types.h> <d3d9caps.h> <d3d8caps.h>
 *
 * The DirectX 7 public headers (<d3dtypes.h>, <d3dcaps.h>, <d3d.h>) and
 * <d3d8types.h> cannot be combined with <d3d9types.h> in one translation
 * unit (duplicate enumerators), so the DX3..DX8 declarations the DDI still
 * needs are provided by d3dlegacy9x.h instead. Do not include those public
 * headers, MinGW's <ddrawi.h>, <d3dhal.h>, <ddk/d3dhal.h> or <dmemmgr.h>
 * together with these headers.
 *
 * Target: i686, MinGW-w64 GCC, -std=c99 or -std=gnu99, also with
 * -Wall -Wextra -pedantic. Structure layout is the compiler's default
 * 32-bit layout (no #pragma pack): every DDI structure here consists of
 * naturally aligned 1, 2 and 4 byte members, so the MSVC /Zp8 default the
 * DDK assumed and GCC's default give the same layout. hal32/ddi/tests/
 * layout.c asserts this for every structure exchanged with the runtime.
 */
#ifndef NV_DDI9X_BASE_H
#define NV_DDI9X_BASE_H

#if !defined(_WIN32) || defined(_WIN64)
#error "hal32/ddi headers describe the 32-bit Windows 9x DDI (i686 only)"
#endif

/* Conflicting headers: refuse them if they came first ... (NV_DDI_REFCHECK
 * is set only by tools/gen/ddi_layout_check.sh, which borrows the legacy
 * declarations to compile a reference header in the DX9 type world) */
#if !defined(NV_DDI_REFCHECK) && (defined(__DDRAWI_INCLUDED__) || defined(__WINE_D3DHAL_H) || \
    defined(_D3DHAL_H_) || defined(__DMEMMGR_INCLUDED__))
#error "do not mix MinGW/Wine <ddrawi.h>/<d3dhal.h>/<dmemmgr.h> with hal32/ddi"
#endif
#if defined(__WINE_D3DTYPES_H) || defined(__WINE_D3DCAPS_H) || \
    defined(__WINE_D3D_H) || defined(__WINE_D3D8TYPES_H) || defined(__WINE_D3D8_H)
#error "hal32/ddi uses the DX9 type world; do not include d3dtypes.h/d3dcaps.h/d3d.h/d3d8types.h"
#endif

#ifndef DIRECT3D_VERSION
#define DIRECT3D_VERSION 0x0900
#endif

#include <stddef.h>
#include <windows.h>
#include <ddraw.h>
#include <d3d9types.h>
#include <d3d9caps.h>
#include <d3d8caps.h>

/* ... and turn later inclusions of the driver-side ones into no-ops, so a
 * stray #include cannot silently bring in a second, different layout. */
#define __DDRAWI_INCLUDED__
#define __WINE_D3DHAL_H
#define _D3DHAL_H_
#define __DMEMMGR_INCLUDED__

/*
 * Anonymous unions: the DDK declares many members inside unnamed unions.
 * They are standard C11 and a GNU extension in C99; __extension__ keeps
 * -pedantic quiet while giving the same member names as the DDK.
 */
#if defined(__GNUC__)
#define DDI_ANON __extension__
#else
#define DDI_ANON
#endif

/* Calling convention of every HAL callback: __stdcall (PASCAL/WINAPI). */
#define DDI_CB WINAPI

#ifdef __cplusplus
#define DDI_EXTERN_C_BEGIN extern "C" {
#define DDI_EXTERN_C_END }
#else
#define DDI_EXTERN_C_BEGIN
#define DDI_EXTERN_C_END
#endif

#endif /* NV_DDI9X_BASE_H */
