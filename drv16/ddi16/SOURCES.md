# 16-bit DDI header provenance

Everything in `drv16/ddi16/` was written for nvlegacy (MIT), following the
owner decision of 2026-11-01 (docs/history.md#2026-11-01-headers-written-fresh): the headers of nv50.drv are
written fresh, not copied from vmdisp9x. Identifiers are the Microsoft
DDK's, so the DDK documentation can be searched for them; numeric values,
member order, member types and layouts are interface facts and were checked
mechanically against the reference below. Comments, file structure and
wording are our own (spot-checked: no word 4-gram of a reference comment
appears in ours).

## Files

| File | Content |
| --- | --- |
| `gdi16.h` | `Enable()` styles, `PTTYPE`, `GDIINFO` and its bit families (`DT_`, `CC_`, `LC_`, `PC_`, `CP_`, `TC_`, `RC_`, `DC_`, `C1_`, `FEC_`), `OBJ_*`, `PDEVICE` and the untyped DDI pointers (`LPPDEVICE`, `LPPBRUSH`, `LPBRUSH`, `LPPPEN`, `LPPCOLOR`, `LPSHORT`), the physical bitmap, `DRAWMODE` + `BKMODE_*`, `FONTINFO` + `PF_*`, `TEXTXFORM`, `QUERYDIBSUPPORT` + `QDI_*` |
| `dibeng16.h` | `DIBENGINE`, `deFlags` bits, access flags, `DIBColorEntry`, `DIB_Pen`, `DIB_Brush1..32` and brush flags, the 42 DIB engine exports that have a prototype (ordinal noted at each) |
| `valmode16.h` | `DISPVALMODE`, `VALMODE_*`, `ValidateMode` |
| `minivdd16.h` | VDD API function numbers `VDD_*`, `DISPLAYINFO`, its `diInfoFlags` bits |
| `dibeng.lbc` | wlib command file for the DIBENG.DLL import library: 46 `++name.DIBENG.ordinal` entries, the export table of DIBENG; a fact list with the same entries as vmdisp9x's `ddk/dibeng.lbc` and `dibeng.def` |
| `layout_allow.txt` | allowlist of the check (see below) |

Use: `#include <windows.h>` (with its GDI part, no `NOGDI`), then
`gdi16.h`, then the others; `hal32/ddi` must be on the include path because
`gdi16.h` takes `DCICOMMAND`/`DCICMD` from `ddhandoff9x.h` rather than
declaring them twice. `RECT`, `POINT`, `RGBQUAD`, `BITMAPINFO`, the
`GetDeviceCaps()` masks and the public escapes (`QUERYESCSUPPORT`,
`GETCOLORTABLE`, `MOUSETRAILS`, ...) come from Watcom's `<windows.h>`. The
headers compile with `wcc -q -wx -we -zW -bt=windows -zu -zls -6` in the
small and large model and at any `-zp` (`make watcom-check`).

## Reference

| Tag | What | Revision | Licence | How it is used |
| --- | --- | --- | --- | --- |
| `vmd` | `ref/vmdisp9x/ddk/gdidefs.h`, `dibeng.h`, `valmode.h`, `minivdd.h`, `dibeng.def`, compiled after vmdisp9x's `winhack.h` prelude (`NOGDI` `<windows.h>`) | JHRobotics/vmdisp9x 767761d | repository MIT (Michal Necasek, JHRobotics); these files carry no Microsoft notice | layout/value reference only, compiled by the check; nothing copied |
| DDK knowledge | Windows 3.1/95/98 DDK documentation of GDIINFO, DIBENGINE, DISPVALMODE, the VDD API and DISPLAYINFO, the .FNT format | — | — | semantics in comments, packing decision |

vmdisp9x's `ddk/ddrawi.h` (Microsoft DDK text) was not used here; the
DirectDraw hand-off is `hal32/ddi/ddhandoff9x.h` (see `hal32/ddi/SOURCES.md`).

## The check

`make drv16-check` (`tools/gen/drv16_layout_check.py`, needs `ref/vmdisp9x`
from `tools/gen/fetch-refs.sh` and Open Watcom; prints SKIP otherwise)
parses our four headers and generates one C table with an expression per
item:

- every structure: `sizeof`, and `offsetof` and `sizeof` of each member;
- every typedef: `sizeof` (a near pointer where a far one belongs shows up);
- every `#define` with a numeric value (including the ones `<windows.h>`
  supplies, so its values are checked against the DDK's too);
- every prototype: return size, argument count, size of each argument
  (`WINAPI` is `__far __pascal`, the callee pops its arguments);
- `dibeng.lbc` against `ddk/dibeng.def`, and the `/* @N */` ordinal at each
  prototype against `dibeng.lbc`.

The table is compiled with wcc 16-bit once on top of our headers (also at
`-zp4`: must be identical) and once on top of the reference headers; the
values are read back from the OMF objects. Items the reference lacks fail
to compile there and are dropped, then reported; they are allowed only if
`layout_allow.txt` names them with a reason, and every allowlist entry must
match something. Per-item table: `build/drv16-check/items.txt`.

Packing: the references set no `#pragma pack` and vmdisp9x builds at wcc's
default `-zp2`. GDI's structures are byte-packed (`FONTINFO` is the .FNT
header from `dfType` on, `dfWeight` at offset 17; `TEXTXFORM.ftAccelerator`
at 15), so our headers wrap every structure in `#pragma pack(__push, 1)` and
the exact comparison uses the reference compiled at `-zp1`. The reference
is also compiled at its own `-zp2`; items that differ there must belong to a
structure listed as `packed` (only `FONTINFO` and `TEXTXFORM`, whose members
vmdisp9x never reads). All other structures have the same layout at
`-zp1` and `-zp2`.

## Result (2026-11-01)

```
drv16-check: our headers: 18 structures (219 members), 12 typedefs, 178 numeric constants, 43 prototypes
drv16-check: 951 items: 948 equal, 0 different, 3 different and allowlisted, 0 not in the reference
drv16-check: at vmdisp9x's own packing (-zp2) 22 items differ, in FONTINFO, TEXTXFORM (byte-packed in GDI)
drv16-check: dibeng.lbc: 46 imports, ordinals as ddk/dibeng.def; 42 prototypes, each with the ordinal of dibeng.lbc
```

Key sizes: `GDIINFO` 110, `DIBENGINE` 48, `FONTINFO` 54, `TEXTXFORM` 19,
`DRAWMODE` 42, physical bitmap 32, `DISPLAYINFO` 50, `DISPVALMODE` 8,
`DIB_Brush8` 142 (also asserted in `make watcom-check`, which needs no
`ref/`).

Not compared: `deCursorExclude`/`deCursorUnexclude` (aliases of member
names, not numbers).

### Deliberate differences (allowlisted)

The reference's prototypes are not used by vmdisp9x for these functions,
and in its small-model build they declare near pointers:

- `DIB_StretchDIBits` argument 11 `lpBits`: ours `LPVOID` (4 bytes), the
  reference `VOID *` (2 bytes, near). The bits live in another segment.
- `DIB_ExtTextOutExt` arguments 13 and 14 (`lpDrawTextBitmap`,
  `lpDrawRect`): ours `LPVOID` (4), the reference `LPVOID *` (2, near).
  They point at driver routines the engine calls back.

With the reference's sizes, the engine would pop 2 or 4 bytes more than the
caller pushed.

### Spelling differences

- Physical bitmap: the DDK calls it `BITMAP`/`LPBITMAP`; `<windows.h>`
  declares the logical bitmap under that name (identical to the first seven
  members), so ours is `PHYSBITMAP`/`LPPHYSBITMAP` (`alias` in the allowlist).
- `DIB_GetPalette`/`DIB_GetPaletteExt` take `LPRGBQUAD`; the reference
  passes an `RGBQUAD` by value (same 4 bytes, but the engine fills a table).
- `DIBENGINE.deBeginAccess`/`deEndAccess` are declared with the parameter
  lists of `DIB_BeginAccess`/`DIB_EndAccess` (the reference leaves them
  unprototyped); a `__loadds` callback of that shape assigns cleanly at
  `-we`.
- `DIB_ExtTextOut`'s `wCount` is `short` (negative: measure only); the
  reference says `int`, the same 2 bytes.

### Left out on purpose

- From `gdidefs.h`: the logical objects and bitmap formats `<windows.h>`
  already has (`LOGFONT`, `LOGPEN`, `LOGBRUSH`, `TEXTMETRIC`,
  `BITMAPINFOHEADER`, ...; the DDK's longer `LOGBRUSH`/`LOGPEN` are passed
  through as `LPVOID`), `SCALABLEFONTINFO`, `BITMAPV4HEADER`, `CIEXYZ`,
  `SCAN`, `DRAWESCAPE`, `REGION`, `BOXTYPE`, font creation constants
  (`OUT_`, `CLIP_`, `FW_`, `FF_`, charsets), `LS_*`, `OS_*` output styles,
  `EGB_*`, printer escapes, `BITMAP_SELECTED`/`BITMAP_64K`, `DIBSIGNATURE`.
  None is used by the display driver; add them when a need appears (the
  check then covers them automatically).
- From `minivdd.h`: the mini-VDD function numbers (`REGISTER_DISPLAY_DRIVER`
  .. `PRE_INT_10_MODE_SET`), port sizes and the VDD state flags. VDD calls
  them in nv50core.vxd; they belong in a 32-bit VxD header.
- Prototypes for `DIB_EnumObj` (@7), `DIB_FastBorder` (@17),
  `DIB_UpdateColors` (@26) and `DIB_DibBltExt` (@401): the reference has
  none, so their parameter lists could not be checked. They are in
  `dibeng.lbc`.

### Doubts

- Return types follow the reference where the DDK documentation may say
  otherwise (`DIB_DibBlt` VOID, `DIB_Inquire` VOID, `DIB_RealizeObjectExt`
  WORD). Return values do not affect the `__pascal` stack, but a wrapper
  that forwards them should check the DDK first.
- `DISPLAYINFO` is the 50-byte Windows 95 layout. Later DDKs may append
  members (multi-monitor); VDD is told the size in ECX.
- `CreateDIBPDevice` returns its result in EAX, not DX:AX (vmdisp9x
  enable.c; noted at the prototype). Call it through a `#pragma aux`
  wrapper.

## Regenerating

Nothing here is generated except `dibeng.lbc`'s content, which is a fixed
fact list. After changing a header run `make drv16-check` (needs
`ref/vmdisp9x`) and `make watcom-check`; a new item the reference lacks
needs an `ours-only` line in `layout_allow.txt` with a reason.
