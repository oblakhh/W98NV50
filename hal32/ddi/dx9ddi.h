/*
 * dx9ddi.h - umbrella header for the Windows 9x DirectDraw / Direct3D
 * driver interface used by nv50hal.dll.
 *
 * Part of nvlegacy (MIT license). See hal32/ddi/SOURCES.md for what each
 * header contains and where it was checked, and docs/ddi/headers.md for
 * coverage and known gaps.
 *
 *   ddi9x_base.h   includes the MinGW public DirectX 9 headers, macros
 *   ddhandoff9x.h  16-bit display driver -> DirectDraw hand-off (DCICOMMAND)
 *   ddrawi9x.h     DirectDraw HAL (ddrawi.h, Win9x layout)
 *   d3dlegacy9x.h  DX3..DX8 public names missing from the DX9 headers
 *   d3dhal9x.h     Direct3D HAL, DrawPrimitives2, GetDriverInfo2
 *
 * Exactly one source file of the DLL should include <initguid.h> before
 * this header so the GetDriverInfo GUIDs are defined there.
 */
#ifndef NV_DX9DDI_H
#define NV_DX9DDI_H

#include "ddi9x_base.h"
#include "ddhandoff9x.h"
#include "ddrawi9x.h"
#include "d3dlegacy9x.h"
#include "d3dhal9x.h"

#endif /* NV_DX9DDI_H */
