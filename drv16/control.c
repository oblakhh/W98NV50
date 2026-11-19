/*****************************************************************************

Copyright (c) 2022-2024 Jaroslav Hensl <emulator@emulace.cz>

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

/* WINAPI Escape/ExtEscape calls ends there.
 *
 * Modified for nvlegacy (drv16/FORKED.md): the escapes a plain display
 * driver answers; DCICOMMAND (the DirectDraw hand-off) comes back with
 * the HAL in phase 3, the FBHDA/TV-out escapes are not ours.
 *
 * OPENGL_GETINFO (phase 8, docs/history/plans/opengl-plan.md 2.1 and G2):
 * Windows 98 SE's OPENGL32.DLL (NT 4's, 4.0.1381.4) asks the display driver
 * for its installable client driver: ExtEscape(QUERYESCSUPPORT) for 0x1101
 * must answer above 0, then ExtEscape(0x1101) with 4 input bytes (a zero
 * DWORD) and a 532-byte output buffer, which it reads as
 *   long version         must be 2
 *   long driver_version  passed to the ICD's DrvValidateVersion
 *   char name[]          single bytes on Windows 9x, the value name under
 *                        HKLM\Software\Microsoft\Windows\CurrentVersion\
 *                        OpenGLDrivers (nv50.inf), whose string is the DLL
 * (read from the DLL's code, docs/ddi/runtime.md 15a).
 */

#include "nv50drv.h"
#include "ddhandoff9x.h"
#include <string.h>     /* _fmemcpy */

#ifndef QUERYESCSUPPORT
#define QUERYESCSUPPORT 8
#endif

#define OPENGL_GETINFO  0x1101

static const struct {
  long version;
  long driver_version;
  char name[8];
} opengl_icd = { 2, NV50_GL_DRIVER_VERSION, NV50_GL_ICD_NAME };

LONG WINAPI __loadds Control(LPVOID lpDevice, UINT function,
  LPVOID lpInput, LPVOID lpOutput)
{
  LONG rc = -1;

  dbg_printf("Control (16bit): %d (0x%x)\n", function, function);

  switch(function)
  {
    case QUERYESCSUPPORT:
    {
      WORD function_code = *((LPWORD)lpInput);
      switch(function_code)
      {
        case MOUSETRAILS:
        case QUERYESCSUPPORT:
        case QUERYDIBSUPPORT:
        case DCICOMMAND:
          rc = DD_HAL_VERSION;      /* DirectDraw hand-off (dd.c) */
          break;
        case NV50_ESC_ACCEL:
        case NV50_ESC_COUNT:
        case NV50_ESC_LOG:
        case NV50_ESC_TRAP:
        case NV50_ESC_DISPSTART:
        case NV50_ESC_SETTINGS:
        case OPENGL_GETINFO:
          rc = 1;
          break;
        default:
          dbg_printf("Control: function check for unknown: %x\n", function_code);
          break;
      }
      break;
    } /* QUERYESCSUPPORT */
    case MOUSETRAILS:
    {
#ifdef DBGPRINT
      if(lpInput)
      {
        int trails = *((int __far *)lpInput);
        dbg_printf("MOUSETRAILS: %d\n", trails);
      }
#endif
      /* JH: mouse trails are disabled! */
      rc = 1;
      break;
    } /* MOUSETRAILS */
    case QUERYDIBSUPPORT:
    {
      dbg_printf("QUERYDIBSUPPORT -> DIB\n");
      return DIB_Control(lpDevice, function, lpInput, lpOutput);
    } /* QUERYDIBSUPPORT */
    case OPENGL_GETINFO:    /* nvlegacy: the OpenGL ICD's name for OPENGL32.DLL */
      if (lpOutput) {
        _fmemcpy(lpOutput, &opengl_icd, sizeof opengl_icd);
        dbg_printf("OPENGL_GETINFO: " NV50_GL_ICD_NAME "\n");
        rc = 1;
      }
      break;
    case DCICOMMAND:        /* nvlegacy: DirectDraw hand-off */
      rc = dd_command( lpInput, lpOutput );
      break;
    case NV50_ESC_TRAP:     /* nvlegacy: provoke a PGRAPH trap (IRQ check) */
      rc = 1 + accel_trap_test();
      break;
    case NV50_ESC_DISPSTART: /* nvlegacy: VBE 4F07, for tools/win98/dispprobe */
      if (lpInput) {
        WORD FAR *in = (WORD FAR *)lpInput;
        WORD x = in[1], y = in[2], ax;
        accel_sync();
        ax = vbe_display_start(in[0], &x, &y);
        dbg_printf("dispstart: 4F07 bl %x x %u y %u -> ax %x (%u,%u)\n", in[0], in[1], in[2], ax, x, y);
        if (lpOutput) {
          ((WORD FAR *)lpOutput)[0] = ax;
          ((WORD FAR *)lpOutput)[1] = x;
          ((WORD FAR *)lpOutput)[2] = y;
        }
        rc = 1 + (LONG)ax;
      }
      break;
    case NV50_ESC_SETTINGS: /* nvlegacy: the driver tab applied settings (nv50drv.h) */
      rc = native_settings();
      break;
    case NV50_ESC_LOG:      /* nvlegacy: statistics to the debug log */
      accel_log();
      rc = 1;
      break;
    case NV50_ESC_COUNT:    /* nvlegacy: GPU operations so far, for gdibench check */
      rc = 1 + (LONG)(accel_count() & 0x3FFFFFFFul);
      break;
    case NV50_ESC_ACCEL:    /* nvlegacy: GPU drawing off/on, for measuring */
    {
      if(lpInput)
        rc = 1 + accel_enable( *((LPWORD)lpInput) );
      break;
    }
  } /* switch */

#ifdef DBGPRINT
  if(rc < 0)
  {
    dbg_printf("Control: unknown code: %d\n", function);
  }
#endif
  /* JH: it's probably not good idea to pass unknown commands directly to DIB  */
  return rc;
}
