# Windows 98 toolchain: what is proven

What is proven about building Windows 98 code with Open Watcom 2 and
MinGW-w64 from Linux: the versions, the C subset both compilers accept,
the link recipes of the VxD, the 16-bit driver and the 32-bit DLLs, the
post-link fixes, the import audit, structured exceptions without
`__try`, SSE2, and the traps found on the way. It is the evidence behind
[build.md](build.md) and CLAUDE.md rule 2. Every fact was measured in the
Ubuntu 24.04 build container (2026-10-24) unless it says otherwise;
nothing here needs the card. The checks that keep these facts true are
`make watcom-check` and `make mingw-check`, both run by `make test` when
the compiler is installed (each prints `SKIP` otherwise).

Contents: Versions; vmdisp9x builds unchanged; vmhal9x (the HAL
template) builds with MinGW; Open Watcom: the portable subset, with
evidence (Warnings are errors for core/ and pushbuf/); api.h ABI: one
layout under four compilers; The 16-bit headers; nv50core.vxd: build
recipe that loads; 16-bit inline assembly; 16-bit NE fixups; 16-bit code
that talks to the GPU; 16-bit driver logging; MinGW DLL recipe and import
findings (Import audit tool); Structured-exception frames without
`__try`; Settled questions; SSE2.

## Versions

| Tool | Version | Used for |
| --- | --- | --- |
| Open Watcom | 2.0 beta snapshot, binaries dated "Oct 24 2026" (`wcc386`, `wcc`, `wasm`, `wlink`, `wlib`, `wrc` in `/opt/watcom/binl64`) | `nv50core.vxd`, `nv50.drv` |
| MinGW-w64 | GCC 13.2.0 (`13-win32`, win32 thread model), binutils 2.41.90, mingw-w64 runtime 11.0.1 (Ubuntu packages), default CRT msvcrt | `nv50hal.dll`, `tools/win98` |
| Host GCC | 13 | `nv50tool`, tests, ABI column |

The table is the Ubuntu 24.04 build container, where every fact in this file
was measured. **The reference host (Ubuntu 26.04.1, 2026-11-01):** Open Watcom 2.0 beta
snapshot dated "Oct 31 2026"; MinGW-w64 GCC 13.2.0 (`13-win32`, package
`gcc-mingw-w64-i686-win32` 13.2.0-6ubuntu1+26.1, the only alternative
installed), binutils 2.45.90, mingw-w64 runtime 13.0.0, default CRT still
msvcrt (`__MSVCRT_VERSION__` 0x600); host GCC 15.2.0; envytools @ f102b82
builds unchanged (its CMake pins `-std=gnu11`). With these, `make test`
(watcom-check and mingw-check included, no SKIP), `make gen-check`,
`make shader-hw-check` (240 programs, 7181 instructions, 0 failures) and
`make ddi-check` (3292 items, 3 without reference, 0 unexplained) all pass,
the same numbers as in the container. Checked again on the
reference host on 2026-11-13: GCC 15.2.0, `i686-w64-mingw32-gcc`
`13-win32`, Python 3.14.4, QEMU 10.2.1, kernel 7.0.0-42-generic.

Environment for Watcom: `WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH
INCLUDE=/opt/watcom/h`. `INCLUDE` is required: vmdisp9x's `dbgprint.c` is
compiled without `-I` and fails with "Unable to open 'stdint.h'" without it.
`watcom_check.py` sets all three itself and finds Watcom through `$WATCOM`,
else `/opt/watcom`.

## vmdisp9x builds unchanged (DESIGN direction 19)

Source: `ref/vmdisp9x` @ 767761d, copied to a scratch directory outside
`ref/` (the ref stays untouched). The only thing missing from the clone
is its `fixlink` submodule (JHRobotics/fixlink @ c1fd1d2, the commit the
superproject pins), cloned from GitHub into `fixlink/`.

    export WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH INCLUDE=/opt/watcom/h
    cd <copy>/vmdisp9x && wmake -h

Result: exit 0 in about 1 s; 22 `wcc`, 29 `wcc386`, 2 `wasm`, 8 `wrc`,
12 `wlink`, 1 `wlib` invocations, one host `gcc` for fixlink. One
compiler warning (`vxd_vesa.c(327): W106 Constant out of range`), one
`-Wformat` warning in fixlink. Outputs, byte-identical across rebuilds:

| File | Bytes | Format (file(1)) |
| --- | --- | --- |
| boxvmini.drv | 16082 | NE for MS Windows 3.x (4.0) DLL |
| qemumini.drv | 16082 | NE |
| vesamini.drv | 16150 | NE |
| vmwsmini.drv | 16144 | NE |
| boxvmini.vxd | 24369 | LE executable for MS Windows (VxD) |
| qemumini.vxd | 24437 | LE |
| vesamini.vxd | 30453 | LE |
| vmwsmini.vxd | 45529 | LE |

The reference host's Oct 31 2026 snapshot gives the same: `wmake -h`
exit 0 in 1.1 s, the same two warnings, all eight outputs at exactly these
byte sizes (2026-11-01).

**The 16-bit drivers this build makes do not load on Windows 98** (all
four .drv; "16-bit NE fixups" below; found with vesamini on the GTS 250,
2026-11-01). The symptoms look like a G92 problem: installed from
vmdisp9x.inf, vesamini offers only 16/256 colours and 16 bit, boots into
VGA, and selecting 16 bit makes Windows report "There is a problem with
your display settings. The adapter type is incorrect, or the current
settings do not work with your hardware." The VBE side is fine: the
VxD's debug log shows the G92's VBE 3.0 BIOS answering, 27 LFB modes
listed, `VESA_init_hw(...) = TRUE`. BOOTLOG.TXT shows `LoadFail =
vesamini.drv Failure code is 0000` right after DIBENG.DLL loads, and a
debug build logging to port 0xE9 prints nothing, not even DriverInit's
first line: KERNEL refuses the module before calling its entry point.
With the one bad fixup retargeted in the binary, vesamini.drv loads, runs
640x480x16 and switches to 1024x768x32 without a restart on the GTS 250
(VBE modes 0x112 and 0x118: vesamini always programs 32 bpp and converts
from a 16-bit shadow; MTRR write-combining over the LFB;
`docs/hw/history.md` 2026-11-01). The short colour list is not
vesamini's either: Display Properties lists colour depths through the
*active* driver, and in 16 colours that is `vga.drv` (the
`MODES\4\640,480` entry vmdisp9x.inf writes), which caps the list; with
vesamini active it offers 24 and 32 bit.

What it needs, precisely:

- **wmake, not GNU make.** The makefile uses wmake syntax (`!ifdef`, `&`
  continuations, `$(%WATCOM)`, inline `<<` link files).
- **No Microsoft DDK.** The DDK-style headers ship with vmdisp9x (MIT at
  repository level, but some, e.g. `ddk/ddrawi.h`, contain Microsoft DDK
  text the MIT grant cannot cover: hal32/ddi/SOURCES.md "Licence
  finding"): `ddk/` (configmg.h, ddrawi.h, dibeng.h, dmemmgr.h,
  gdidefs.h, minivdd.h, tvout.h, valmode.h) and `vmm.h`, `vpicd.h`,
  `vxd.h`, `minidrv.h` at the top. The DIBENG import library is built from
  a text list: `wlib -b -q -n -fo -ii @ddk/dibeng.lbc dibeng.lib`. The
  makefile can optionally use the DDK's 16-bit `RC.EXE` (`DDK98_PATH`) for
  its `-40` flag; the default path is `wrc` followed by `fixlink -40`.
- **Assembler: Open Watcom `wasm`** (2 files, MASM-style syntax). No JWasm
  or MASM.
- **fixlink**, a host tool built with `gcc` from the submodule:
  `-vxd32` repairs wlink's LE object layout and flags (without it the VxD
  does not load, per fixlink's README), `-40` sets the NE expected Windows
  version to 4.0, `shared` (fixlink `-shared`, for the HAL, below) marks PE sections shared.
- Link recipes: 16-bit driver `system windows dll initglobal`, start
  `DriverInit_`, `library dibeng.lib`, `library clibs.lib`; VxD
  `system win_vxd dynamic`, `option nodefaultlibs`, `export VXD_DDB.1`,
  all segments `PRELOAD NONDISCARDABLE`, then `fixlink -vxd32`.
- Compiler flags (copy these for `drv16/` and `vxd/`):
  16-bit `wcc -q -wx -s -zu -zls -6 -fp6 -zW` (small model, C89 mode);
  VxD `wcc386 -q -wx -s -zls -mf -DVXD32 -fpi87 -ei -oeatxhn -6s -fp6 -d0`.

## vmhal9x (the HAL template) builds with MinGW

`ref/vmhal9x` @ 8bc480e, copied to a scratch directory, submodules
cloned at their pinned commits: nocrt @ 0a09a82, fixlink @ a055481,
regex-nocrt @ d50b757. `config.mk` from `config.mk-sample` with
`CC=i686-w64-mingw32-gcc`, `WINDRES`/`DLLTOOL` likewise, `HOST_CC=gcc`;
`make -j2 GIT=false` succeeds in 15 s: vmhal9x.dll 244736, vmhal3d.dll
192000, vmdisp9x.dll 39936, tray3d.exe 50688, vesamode.exe 55808 bytes.

How JHRobotics links a Win9x-safe DLL:

- **No MinGW CRT and no msvcrt at all.** `-ffreestanding -nostdlib
  -nodefaultlibs -fno-exceptions`, plus their own `nocrt` library (heap
  over `HeapAlloc`, string and math functions, file I/O over `CreateFileA`)
  and a `nocrt_dll.c` entry point. Link libraries: `-luser32 -lkernel32
  -lgcc -lgdi32 -ladvapi32`.
- `-march=pentium2 -mtune=core2` (SSE off by implication), `-O3`.
- `-Wl,--dll,--exclude-all-symbols,--disable-dynamicbase,--disable-nxcompat,
  --subsystem,windows,--image-base,0xB00B0000,--strip-all` and a `.def`.
- **Image base above 2 GB plus `fixlink -shared`** on vmhal9x.dll, which
  marks every section shared. fixlink's README: "Required for DirectDraw
  driver development"; it emulates MS link's `/shared`. `nv50hal.dll` does
  the same (image base 0xB0100000, `w9xfix.py shared`) and loads and works
  under DirectDraw (2026-11-02, settled question 4 below).
- `check_imports.py` on the results: only kernel32, user32, gdi32 and
  advapi32, no TLS directory, subsystem 4.0, nothing on the provisional
  denylist. These DLLs run on real Win98 (SoftGPU), so their import sets
  are a useful known-good sample.

## Open Watcom: the portable subset, with evidence

Every row is a probe in `tools/gen/watcom_probes/`, compiled by
`make watcom-check` with the VxD flags (wcc386, `-zastd=c99`) and the
nv50.drv flags (wcc, default C89 mode, as vmdisp9x). A changed fact fails
the check.

| Construct | wcc386 (VxD) | wcc (16-bit) | Probe |
| --- | --- | --- | --- |
| `//` comments, also in headers | ok | ok | line_comment |
| designated initialisers (`.a =`, `[2] =`, `.in.b =`, out of order; data verified) | ok | ok | designated_init |
| `inline`, `__inline`, `_inline` | ok | ok | inline_keyword |
| `__VA_ARGS__` macros (os.h) | ok | ok | variadic_macro |
| `long long`, `__int64` | ok | ok | long_long |
| declarations after statements | ok with `-zastd=c99` | **fails** in C89 mode | mixed_decl |
| `for (int i = ...)` | ok with `-zastd=c99` | **fails** in C89 mode | for_decl |
| `restrict` | ok with `-zastd=c99` | **fails** in C89 mode | restrict_kw |
| compound literals `(struct s){...}` | not parsed (**E1063** Missing operand) | same | compound_literal |
| local aggregate with non-constant initialiser `{ x, x + 1 }` | **E1054** | **E1054** | nonconst_aggregate_init |
| local aggregate `= { 0 }` (no memset emitted) | ok | ok | zero_aggregate_init |
| local aggregate with designators, casts, `sizeof(...)`, `&static_object` | ok | ok | constant_aggregate_forms |
| variable-length arrays | **E1054** | **E1054** | vla |
| `_Static_assert` | **fails** | **fails** | static_assert |
| `typedef char x[(cond) ? 1 : -1]` assertion | ok, and fires | ok, and fires | neg_array_assert(_fires) |
| `size_t` without a header | **E1011** | **E1011** | size_t_no_header |
| `<stdint.h>` `uint32_t *` vs types.h `u32 *` | **E1176** (unsigned int vs unsigned long) | ok | stdint_u32_mismatch |
| plain `char` | **unsigned** | **unsigned** | char_unsigned |
| `sizeof(enum)` | int with `-ei` (VxD flags) | 1 byte (no `-ei`) | enum_size_ei |
| default struct packing | `-zp8` (u64 after u32 at 8) | **`-zp2`** (at 4) | pack_default |
| `__builtin_*` | W131 "no prototype", then link error | same | builtin_expect |
| 64-bit `*`, `<<`, `>>` | calls `__U8M`, `__U8LS`, `__U8RS` | helpers too | i64_mul_shift |
| 64-bit `/`, `%` | calls `__U8D` | helpers too | i64_div |
| float to integer | calls `__CHP` | helpers too | float_to_int |
| `alloca` | references CRT `__GRO`, `stackavail` | same | alloca_crt |
| predefined OS macros | `__LINUX__`/`__UNIX__` on a Linux host unless `-bt=` is given; `-bt=nt` defines `_WIN32`, `-bt=windows` `__WINDOWS__`/`__WINDOWS_386__` (Win386 extender); `-bt=vxd` only `__VXD__` | `-bt=windows`: `__WINDOWS__` | host_macro |

Consequences, enforced:

- **The real limits** are VLAs, compound literals, `_Static_assert` and
  non-constant local aggregate initialisers, which CLAUDE.md rule 2
  states. `//` in headers and designated initialisers are fine with Open
  Watcom 2 (they were true limits of Open Watcom 1.9, which vmdisp9x's
  README still names).
- **Watcom builds of `core/` need `-zastd=c99`** (GCC code freely mixes
  declarations and statements). The headers nv50.drv includes must also
  compile in C89 mode, because the 16-bit flags copied from vmdisp9x do not
  pass `-zastd=c99`; watcom-check compiles them that way.
- **`char` signedness differs** from x86 GCC. Use `s8`/`u8` wherever the
  sign matters. (Not checkable by regex; keep it in review.)
- **Enums never go in api.h structures.** Their size depends on `-ei` and
  on 16 vs 32 bits. `abi_layout.py` rejects any api.h member that is not
  u8..u64/s8..s64/gpu_addr or an earlier api.h struct.
- **The VxD needs Watcom's 64-bit helpers.** Linking the core objects into
  a stub VxD (`system win_vxd dynamic`, `option nodefaultlibs`) fails with
  `__U8LS`, `__U8RS`, `__U8M` undefined (from bar.c, instmem.c, fence.c,
  pb.c). Adding `library $(%WATCOM)/lib386/nt/clib3s.lib` resolves them and
  the map shows only modules `i8s` and `i8m` pulled in; `__U8D`/`__I8D`
  live in module `i8d`. The three modules import nothing and export
  exactly `__U8M __I8M __U8LS __I8LS __U8RS __I8RS __U8D __I8D` (checked
  after extracting them). `vxd/Makefile` links `clib3s.lib` itself, and
  watcom-check step 7 checks that only i8d, i8m and i8s come in (section
  "nv50core.vxd: build recipe that loads" below). The stricter
  alternative, a private library so nothing else in the C library can be
  resolved by accident: `wlib -q $(%WATCOM)/lib386/nt/clib3s.lib :i8s
  :i8m :i8d` (`:` is the extract command of the Unix-hosted wlib; `*` on
  DOS/Windows hosts), then `wlib -q -n i64.lib +i8s.o +i8m.o +i8d.o`, and
  `library i64.lib`.
  watcom-check enforces the other half: the core's objects may import only
  `os_*` functions declared in `core/os/os.h` and those eight helpers.
- The VxD check flags are vmdisp9x's plus `-zl -zastd=c99 -bt=vxd -we
  -wcd=303 -fr` (see the comment in `watcom_check.py`). `-bt=vxd` defines
  only `__VXD__`, keeping `__LINUX__` out of a VxD build on a Linux host
  without selecting the Win386 extender target that `-bt=windows` means
  for wcc386; nv50.drv's flags keep `-bt=windows` (16-bit Windows is its
  target). `-fr` stops Watcom writing `.err` files into the working
  directory. Portable code must test only `NV50_HOST_LINUX`, `__WATCOMC__`,
  `__386__`, `__MINGW32__`.

### Warnings are errors for core/ and pushbuf/

watcom-check compiles `core/` and `pushbuf/` with `-wx -we` (all
warnings, fatal; only W303 "parameter not referenced" is off, matching
GCC's `-Wno-unused-parameter`). GCC with `-Wall -Wextra` does not warn
about all of these, so code that is clean on Linux can fail here. The
ones a branch author is most likely to hit, each reproduced with wcc386:

| Warning | Typical trigger | Usual fix |
| --- | --- | --- |
| W200 'x' has been referenced but never assigned a value | `u32 x; ... return x;` on a path where nothing assigns it | initialise at the declaration |
| W201 Unreachable code | a statement after `return` or `goto`; `if (0) ...` from a debug macro that expands to a constant | delete the dead statement; make debug switches `#if`, not `if` |
| W124 Comparison result always 0/1 | `u8 c; c > 300`, range checks against a narrower type | compare in the right type or drop the test |
| W136 Comparison equivalent to 'unsigned == 0' | `u32 n; n <= 0` | write `n == 0` |
| W135 Shift amount too large | `1ul << 32` on a 32-bit type | shift a `u64` (`(u64)1 << 32`) |
| W139 Divisor for modulo or division operation is zero | a constant-folded `/ 0`, e.g. a macro with a zero argument | guard the division |
| W202 Symbol has been defined, but not referenced | an unused local variable, or an unused **non-inline** `static` function | delete it, or make a header helper `static __inline` (unused inline statics do not warn) |

**shader/ is compiled with `-wx` but without `-we`.** It is linked only
into nv50hal.dll, which MinGW builds; Watcom compiles it solely to hold it
to the language subset of CLAUDE.md rule 2. Language errors (VLA,
compound literal, ...) still fail the check; Watcom-only warnings in
`shader/` are printed as notes. Making them fatal would block shader work
on a compiler that never ships that code.

`tools/gen/check_portable.py` (always run by `make test`, no Watcom needed)
carries a regex version of each of these limits plus the core-only rules
(no C library calls or headers, no floating point), each with a comment
naming the probe that motivates it. The three rules found false were
removed.

## api.h ABI: one layout under four compilers

`tools/gen/abi_layout.py` parses `api.h`, generates a C file whose only
content is a constant table (marker, then sizeof of every struct and
offsetof/sizeof of every member), compiles it with each compiler and reads
the table back out of the object file: ELF and COFF directly, Watcom OMF
by reassembling LEDATA records. Nothing has to run on the target.

Found: **api.h version 1 did not have one layout.** `struct nv50_info`
was 108 bytes under wcc (16-bit, `-zp2`) and 112 under the others;
`struct nv50_chan_create_out` had `fence_gpu` at 44 under wcc and 48
elsewhere (sizeof 56 vs 64). The header's claim "packed to 4 bytes" held
for no compiler: wcc386 and MinGW align u64 to 8, wcc to 2.

Fixed in api.h version 2: explicit padding (`reserved[9]` in nv50_info,
`pad0`/`pad1` in nv50_chan_create_out). The rule api.h states, and
`abi_layout.py` enforces on the host GCC column (so it holds even when a
compiler is missing): every u64 member at an offset multiple of 8, and
every struct that contains a u64 with sizeof a multiple of 8. Structs of
u32 only may be any multiple of 4 (9 of the 18 are, e.g. nv50_bo_free_in
12, nv50_mode 28, nv50_reg_out 4). The parser rejects unions, anonymous
or nested struct definitions and anything between `}` and `;`
(attributes, typedef names), so nothing escapes the check silently. The
32-bit and 64-bit layouts did not move;
only the 16-bit one did, but the version is bumped because the layout as
seen by one client changed. watcom-check showed 18 structs, 168 values
identical across host GCC (x86-64), MinGW i686, wcc386, wcc386 `-zp1`,
wcc (16-bit) and wcc `-zp1` at version 2, so the layout no longer depends
on packing; at api.h version 9 it is 40 structs, 550 values (2026-11-14).

## The 16-bit headers

`types.h`, `api.h`, `pushbuf/pb.h` and `pushbuf/nv50_classes.h` compile
with wcc in the nv50.drv mode (C89, small model, `-zW`, warnings as errors)
and also in the medium, compact and large models. In the small model
`struct pb`'s pointers are 2-byte near pointers (verified with a sizeof
assertion), so pb.h's inline writers can address one 64 KB segment, not a
256 KB pushbuffer through a flat selector; nv50.drv therefore links
`pushbuf/pb.c` with far pointers and a DPMI selector for each of the
pushbuffer, IB ring, control page and fence page (settled question 3).
Also: `u32` is `unsigned long` in 16-bit code, so a 16-bit printf needs
`%lu`/`%lx`.

## nv50core.vxd: build recipe that loads

What `vxd/Makefile` does, each part shown to work by the VxD loading on
Win98 SE (2026-11-01, `docs/hw/history.md`):

- **GNU make drives wcc386/wlink directly**; no wmake. Compiler flags are
  `watcom_check.py`'s `VXD_FLAGS` (the ones the portable core is proven
  with), `-bt=vxd`, `-6s` stack calling convention.
- **wlink:** `system win_vxd dynamic`, `option nodefaultlibs`, every
  segment `PRELOAD NONDISCARDABLE`, `export NV50CORE_DDB.1`, and
  `library $WATCOM/lib386/nt/clib3s.lib` for the 64-bit helpers only (the
  map shows modules i8d, i8m, i8s and nothing else; `make watcom-check`
  step 7 enforces it).
- **Post-link fix: `tools/gen/w9xfix.py vxd`**, our replacement for
  `fixlink -vxd32`: every LE object gets the EXECUTABLE flag and relocation
  base 0. On vmdisp9x's vesamini.vxd its output is byte-identical to
  fixlink's (`w9xfix.py expver` likewise to `fixlink -40` on an NE file).
  This settles question 4 below without carrying fixlink.
- **The DDB need not be first.** Ours is at 0002:797c (after CONST and
  CONST2) and loads; vmdisp9x's `VXD_DDB` is not first either (0002:0e4c in
  vesamini.vxd), despite a source comment saying it must be.
- **VMM calls:** register services as `#pragma aux` byte sequences
  (`CD 20 svc dev`); C-convention services as naked `__cdecl` functions
  whose body is the dynalink in jump form (`int 20h; dw 0x8000+svc; dw 1`,
  `vxd/vmm9x.c`), so VMM returns straight to our caller. `_PageAllocate`'s
  EDX:EAX result comes back as an `unsigned long long`. The control
  procedure is a naked wrapper that pushes EAX..EDI for a `__cdecl` C
  function and turns its result into the carry flag.
- **Dynamic loading for development:** `CreateFile("\\.\D:\NV\NV50CORE.VXD",
  0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL)` loads it from
  that path (Sys_Dynamic_Device_Init), and closing the handle unloads it
  (Sys_Dynamic_Device_Exit), so a new build needs no reboot.
  `_MapPhysToLinear` hands back the same linear addresses on every load
  (BAR0 e55c0000, BAR1 8312a000, BAR3 e6600000 in the VM), so reloading
  does not leak address space.

## 16-bit inline assembly (Open Watcom 2.0 wcc)

Found writing a 16-bit protected-mode test program (2026-11-01):

- With Watcom's default 16-bit register calling convention, function
  parameters live in registers (DX:AX for a `u32`), and an `_asm` block
  that names one fails with "E1156: Assembler error: 'Operand is
  expected'", reported at the function's first line. Copy them to statics
  (or locals the compiler keeps in memory) first.
- `seg` (and other assembler operators) cannot be C variable names used in
  `_asm`; same error message.
- 32-bit registers need `-3` (or higher) and no `.386` directive inside
  `_asm` (that is a syntax error there).

## 16-bit NE fixups

**Open Watcom 2.0 (Oct 31 2026 snapshot) builds NE modules Windows 98
refuses from vmdisp9x's source** (upstream builds with Open Watcom 1.9,
vmdisp9x README). vmdisp9x's `init.c` locks its code segment with

    extern char __based( __segname( "_TEXT" ) ) *pText;
    GlobalSmartPageLock( (__segment)pText );

wcc gives `__segname("_TEXT")` in that data-pointer context a second,
empty `_TEXT` segment of class FAR_DATA (`wdis init.obj`: two `_TEXT`
SEGDEFs, the second one the target of `push _TEXT`). wlink assigns it
segment 3 (`vesamini.map`: `_TEXT FAR_DATA AUTO 0003:0000 00000000`),
leaves the empty segment out of the NE segment table (2 entries) and keeps
the SEGMENT fixup to it. KERNEL's LoadModule then fails with code 0 before
the entry point runs. The same fixup is in boxvmini, qemumini and vmwsmini.
Retargeting that one relocation record to segment 1, where `_TEXT` really
is, makes vesamini.drv load and work (above).

Rules for drv16:

- No `__segname()`-based pointers. The code selector comes from a far
  function pointer (`(void (__far *)(void))DriverInit`, high word), which
  links to a valid fixup.
- Every .drv the build makes goes through `tools/gen/check_ne.py check`
  (dangling segment fixups, module indexes, fixup chains, entry table,
  `--min-expver 4.0` after fixlink -40); `check_ne.py dump` lists the
  segments and fixups.
- `make watcom-check` step 6 links both idioms with the drv16 link recipe
  (`system windows dll initglobal`) and expects check_ne to flag the
  `__segname` one and pass the far-function one. If a Watcom update stops
  emitting the dangling fixup, that step fails and this section needs
  revising.

## 16-bit code that talks to the GPU (nv50.drv)

Four traps of linking pushbuf/pb.c into nv50.drv (wcc, small model,
`-zu`), each hit on the card (2026-11-01, 2026-11-02). `make watcom-check` compiles pb.c and pb_nv50.c 16-bit with warnings
as errors; the first two are runtime traps that compiler can't catch.

- **A `u32` load or store is two 16-bit accesses.** wcc with `-6` still
  splits `*(volatile u32 __far *)p = v` into `mov es:[bx],cx` /
  `mov es:2[bx],dx`. The GPU's channel control area wants 32-bit accesses
  only (envytools fifo/dma-pusher.rst: "Everything in the area should be
  accessed as 32-bit integers, like almost all of the MMIO space"). Split
  IB_PUT stores made the pusher fetch IB entries that were never written
  (DMA_PUSHER IB_EMPTY, `docs/hw/history.md`). pb.h's `PB_RD32`/`PB_WR32` are
  one `mov eax, es:[bx]` / `mov es:[bx], edx` in 16-bit builds (`#pragma
  aux` with `.386`, which is allowed there, unlike inside `_asm`). Use them
  for every register access and for every word the GPU reads or writes
  (ring, IB, fence page). A split fence read can also tear when the
  sequence number crosses 0xFFFF.
- **Code that runs at interrupt time must not change 32-bit register
  state.** USER calls a display driver's MoveCursor, SetCursor and
  CheckCursor from the mouse and timer interrupts, on top of whatever
  16-bit code was running, and nothing saves the upper halves of EAX..EDI
  for it. A helper that loaded a 32-bit value through EAX/EDX hung Windows
  at random (`docs/hw/history.md` 2026-11-02). PB_RD32/PB_WR32 therefore do
  their work in ECX between `push ecx` and `pop ecx`, and touch only AX
  and DX; `wdis` over accel.obj, pb.obj and pb_nv50.obj shows no other
  32-bit register use (wcc itself emits none in this code). Keep it so,
  and keep VxD calls out of the interrupt-time paths.
- **`&local` is not a near pointer.** With `-zu` (SS != DS, required for
  a driver called on other stacks), the address of a local is
  SS-relative. Passing it where a near pointer is expected truncates it
  (W112 "Pointer truncated"). Pass by value, or declare the parameter
  `FAR`.
- **`[esp]` is not the stack top.** pb.c's 32-bit write barrier
  `lock or dword ptr [esp], 0` uses all of ESP, whose upper half is
  undefined in 16-bit code: fatal exception 0B in nv50.drv. The 16-bit
  build locks a word in DS instead.

## 16-bit driver logging

**Port 0xE9 works from ring-3 16-bit code in the System VM** (2026-11-01,
Win98 SE in the VM): a Win16 test app doing `outp(0xE9, c)` lands its
line in `$DEBUGCON` (vm.conf: `debugcon.log` in the VM directory), which
run-win98.sh connects with `-debugcon file:$DEBUGCON`; DEBUG.EXE's `o e9
41` in a DOS box does too. nv50.drv's debug build logs there (vmdisp9x's
`dbgprint.c` with port 0xE9 and no UART setup or LSR polling). The VxD
logs at ring 0 to COM1 (`$SERIAL`, `serial.log`). Not established:
whether ring-3 writes to a COM port reach QEMU. On a real machine without
QEMU, port 0xE9 goes nowhere.

**On a PC the log goes into the VxD's memory** (api.h "log"; in the VM
2026-11-10, on the test PC 2026-11-15): nv50core.vxd keeps a 4 MiB ring
of locked pages (`core/logring.c`, `vxd/log.c`) with its own lines and
those nv50.drv and
nv50hal.dll send with LOG_WRITE; `tools/win98/nvlog` reads it into
`C:\NVLOG.TXT`. Which way each part logs follows the registry's `LogTo`,
else whether port 0xE9 reads back 0xE9: QEMU's debugcon device answers
reads with its `readback` property, 0xE9 by default (hw/char/debugcon.c,
from memory of QEMU's source; confirmed in the VM 2026-11-10, where the
VxD logged `LogTo 0 (automatic, QEMU's debugcon), port 0xE9 reads e9`,
and `LogTo` 2, a PC's path, sent nv50.drv's and the HAL's lines to the
ring), while on a PC nothing decodes the port and it reads 0xFF. Under QEMU everything stays as above;
on a PC nv50.drv and the HAL send each line to the ring (one PM API call
or DeviceIoControl per line) and the VxD leaves COM1 alone unless `LogTo`
asks for it (an enabled UART makes each character wait ~87 us with
interrupts off). The ring does not survive a reboot; `nvlog /follow`
keeps a file current for hangs.

**nv50.drv's DGROUP moves in linear memory after DriverInit** (the VM and
the test PC, 2026-11-15): its selector stays, its base does not (VM:
`90969640` before, `909ac480` from the first Enable on; the test PC:
`9077c640`, then `907bf480`, also at the first Enable), although the
linker marks the data segment `preload fixed`. A linear address of
anything in DGROUP (what LOG_WRITE and CURSOR_SET take) is computed from
`GetSelectorBase` when it is used, never kept: a log buffer address kept
from DriverInit sends every later line to the ring as the bytes of other
code. `drv16/dbgprint.c` notes a move in the ring.

## MinGW DLL recipe and import findings (DESIGN direction 17)

Probe DLL `tools/win98/hellodll/` (not the HAL): GET_INFO over
`DeviceIoControl`, msvcrt `malloc`/`free`, a 64-bit division, x87 float
and a 256-byte struct copy. Build: `make -C tools/win98 hellodll`, audit:
`make mingw-check`.

    i686-w64-mingw32-gcc -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables \
        -std=c99 -Wall -Wextra \
        -I../../core/include -shared -nostartfiles -static-libgcc -Wl,-e,_DllMain@12 \
        -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows -s \
        hellodll/hellodll.c hellodll/hellodll.def -o hellodll.dll

Result: 5120 bytes; imports KERNEL32 (CloseHandle, CreateFileA,
DeviceIoControl, DisableThreadLibraryCalls, GetLastError, GetTickCount,
OutputDebugStringA) and msvcrt (malloc, free) only; no TLS directory;
subsystem and OS version 4.0; `.reloc` present; `__udivdi3` linked
statically from libgcc; no SSE instructions in the disassembly; memset,
memcpy and strlen were inlined. Exports come from the `.def` only (with
`__declspec(dllexport)` as well, the decorated `Name@N` forms are exported
too). `-fno-asynchronous-unwind-tables` removes our objects' `.eh_frame`
(C, no exceptions, nothing reads it); the DLL still carries a 0xdc-byte
`.eh_frame` because libgcc's own `_udivdi3.o` is built with unwind tables.

The **default MinGW DLL startup** (`-shared` without `-nostartfiles`) is
what to avoid. Same source, 14848 bytes:

| Import | Pulled in by (ld `-y` trace) |
| --- | --- |
| KERNEL32 Sleep | `dllcrt2.o` |
| KERNEL32 LoadLibraryA, GetProcAddress, FreeLibrary, GetModuleHandleA | `crtbegin.o` (EH frame registration via libgcc_s lookup) |
| KERNEL32 VirtualQuery, VirtualProtect; msvcrt vfprintf, fwrite, abort; `_iob` via `libmsvcrt.a(acrt_iob_func.o)` | `libmingw32.a(pseudo-reloc.o)` (runtime pseudo-relocations and their error report) |
| KERNEL32 TlsGetValue, InitializeCriticalSection, Enter/Leave/DeleteCriticalSection; msvcrt calloc | `libmingw32.a(tlsthrd.o)` |
| msvcrt calloc, realloc | `libmsvcrt.a(onexit_table.o)` |
| msvcrt strlen, strncmp | `libmingw32.a(pesect.o)` |
| msvcrt _initterm, _amsg_exit, _lock, _unlock | DLL startup and onexit code (not individually traced) |

and a **TLS directory with 2 callbacks** (`tlssup`), which DESIGN 17
forbids; Microsoft documents that static TLS in a DLL loaded with
LoadLibrary does not work before Vista. None of these imports is known to
be missing on Windows 98 SE: the KERNEL32 ones are Win95-era APIs, and the
msvcrt ones (`_lock`, `_unlock`, `_iob`, `_initterm`, `_amsg_exit`) are
believed present in the VC6-era msvcrt.dll that 98 SE ships, but that is
**unverified** until the real export list is in the tree.

**Correction (2026-11-03): `-nostartfiles` does not drop the default
libraries.** The gcc driver still adds `-lmingwex -lmsvcrt`, so a call GCC
emits on its own (memset for zeroing a large struct, memcmp for a struct
compare) binds to msvcrt.dll even when the source never names it.
nv50hal.dll imported memset and memcmp that way. For a DLL in the shared
arena that is a crash: the one import table is patched by the first
process, and msvcrt.dll is per process (absent altogether from a process
with a static C runtime). hal32 therefore links with `-nodefaultlibs`, supplies
memset/memcpy/memmove/memcmp in crt.c (compiled with
`no-tree-loop-distribute-patterns`, so GCC does not turn the loops back
into calls to themselves) and runs `check_imports.py --only-dlls
kernel32.dll,user32.dll` (2026-11-08: `,advapi32.dll` too, for the
PsDebug registry value; ADVAPI32 is in the shared arena on Win98 SE,
image base 0xBFE80000 in the VM's copy, like KERNEL32 0xBFF70000, USER32
0xBFC00000 and GDI32 0xBFF20000, while MSVCRT's 0x78000000 is per
process; its registry calls are VxDCalls into VMM, hal32/design.md
section 1).

Recommendations for `hal32/`: link as hellodll does (`-nostartfiles`, own
`DllMain` entry, `.def` exports), or go further to vmhal9x's `-nostdlib`
plus a small CRT if msvcrt turns out to be a problem; use the win32 thread
model compiler (`i686-w64-mingw32-gcc` here is `13-win32`; the `-posix`
variant links winpthreads, whose imports were not audited); add
`--image-base` above 0x80000000 and `fixlink -shared` as vmhal9x does.
What `hal32/Makefile` does since the 2026-11-03 correction: `-nostartfiles
-nodefaultlibs`, its own `DllMain`, `.def` exports, image base 0xB0100000,
`w9xfix.py shared`, imports from kernel32, user32 and advapi32 only, and
no msvcrt at all (the SSE2 flags are in the last section).
`shader/ir/ir.c` uses `calloc`/`realloc`/`free`, which the HAL's `crt.c`
supplies over `HeapAlloc` on the process heap, but it means `shader/` is
not ring-0 code.

### Import audit tool

`tools/gen/check_imports.py` reads PE files directly (import, delay-import,
export and TLS directories per the PE/COFF specification):

    check_imports.py imports X.dll        # "DLL NAME" per import
    check_imports.py exports KERNEL32.DLL # every exported name, then "#ordinal"
    check_imports.py check X.dll --exports DIR --deny FILE

`check` fails on an import missing from `DIR/<dll>.txt` (a DLL without a
list fails too), on a denylisted import, on a TLS directory, and on a
subsystem version above 4.0.

**The real lists exist (2026-11-01).** `tools/win98/exports/win98se/*.txt`
come from the VM's own DLLs (Windows 98 SE via QuickInstall "Patched, Stock
Installation", plus DirectX 9.0c; copied out of the disk image with
`qemu-img convert -O raw` + `mcopy -i disk.raw@@1M`, since libguestfs cannot
read Ubuntu's root-only /boot/vmlinuz): KERNEL32 4.10.0.2222, USER32
4.10.0.2231, GDI32 4.10.0.2225, ADVAPI32 4.80.0.1675, MSVCRT 6.0.8397.0,
DDRAW 4.9.0.904 (DirectX 9.0c), 5825 names. USER32/GDI32/ADVAPI32 carry
updates over the original SE build; an export in them may be missing on an
unpatched SE. `make mingw-check` uses the lists. The suspects below are
settled by them: EncodePointer/DecodePointer absent, InitializeCriticalSection
AndSpinCount present, `_aligned_malloc`, `_get_errno`, `*_s` absent; also
absent and easy to hit: C99 `vsnprintf` (only `_vsnprintf`), `strtoull`,
`GetFileSizeEx`, `SetFilePointerEx`.

**Making the real Win98 SE lists (as done above):** copy
`C:\WINDOWS\SYSTEM\KERNEL32.DLL`, `USER32.DLL`, `GDI32.DLL`,
`ADVAPI32.DLL`, `MSVCRT.DLL` and `DDRAW.DLL` out of the guest (transfer
disk, docs/environment.md; `tools/vm/vmget.sh` does it while the guest is
shut down), then

    for d in kernel32 user32 gdi32 advapi32 msvcrt ddraw; do
        python3 -I tools/gen/check_imports.py exports $d.dll > tools/win98/exports/win98se/$d.txt
    done

and commit the lists (they are interface facts, a few KB each; not the
DLLs). `make mingw-check` picks up `tools/win98/exports/win98se/` as soon
as it holds `.txt` files. `i686-w64-mingw32-objdump -p KERNEL32.DLL`
shows the same table under "[Ordinal/Name Pointer] Table" if a
cross-check is wanted.

Before the real lists existed, a provisional deny list (removed
2026-11-14) flagged 39 imports with evidence: Vista-only APIs
(declared only under `_WIN32_WINNT >= 0x0600` in the MinGW-w64 headers),
NT5-only APIs (declared only under `_WIN32_WINNT >= 0x05xx` with no
`_WIN32_WINDOWS` alternative in ReactOS's PSDK winbase.h), and
`__acrt_iob_func` (supplied by the MinGW-w64 import library because
msvcrt.dll lacks it). A header guard is evidence, not proof. Suspects left
out for lack of evidence: EncodePointer/DecodePointer,
InitializeCriticalSectionAndSpinCount, and post-VC6 msvcrt names
(`_aligned_malloc`, `_get_errno`, `*_s`); the real lists settled them
(above). One of its entries was even wrong: KERNEL32 `GetErrorMode` (a
`[vista]` guess) is in Win98 SE's KERNEL32 export list. `check_imports.py`
keeps its `--deny FILE` option for such lists.

## Structured-exception frames without `__try`

MinGW's GCC (13-win32 here) has no `__try`/`__except` for 32-bit code.
nv50hal.dll links its own frame (`hal32/design.md`; established
2026-11-14):

- **The frame is a top-level `__asm__` in a C file**
  (`hal32/seh.h` `SEH_TRAMPOLINE_ASM`, instantiated in `hal32/guard.c`
  and `tools/win98/sehtest`): gas assembles it with the rest of the
  translation unit; the symbols carry MinGW's leading underscore
  (`_hal_guard_run`), the handler is an ordinary cdecl C function
  `int h(EXCEPTION_RECORD *, void *frame, CONTEXT *, void *)` whose
  address the trampoline stores into the registration record at
  `fs:[0]`. Offsets into the C struct are asserted with
  `__builtin_offsetof` under `__i386__`.
- **Windows 98 SE takes such a frame as it is**: a fault in ring-3
  32-bit code reaches the innermost frame of the faulting thread first,
  the handler may call `RtlUnwind` and jump back into the trampoline,
  or change the CONTEXT and continue; a handler in the shared arena with
  its record on the application's stack is accepted (no SafeSEH, no
  vectored handlers); a fault inside the handler reaches the same frame
  again (sehtest and the HAL, docs/ddi/runtime.md section 10).
- **`RtlUnwind` is KERNEL32's** (`_RtlUnwind@16` in MinGW's
  `libkernel32.a`, in Win98 SE's export list) and **keeps only ESP and
  EBP**: it returns through VWIN32's continue service with EBX, ESI and
  EDI as it had them (disassembly of KERNEL32 4.10.2222 at 0xBFF88388).
  Called from C it breaks GCC's callee-saved registers; `SEH_UNWIND_ASM`
  saves them around the call, as Microsoft's `__global_unwind2` does.
- **The x87 state after a fault**: the resume path runs `fnclex` and
  `emms` (all tags empty, the control word kept); with two values left
  on the x87 stack by the faulting code, 8 loads afterwards sum right
  (sehtest case 10). `emms` needs MMX, which every SSE2 CPU has.
- **The map file survives `-s`**: `-Wl,-Map,build/win98/hal32/nv50hal.map`
  lists every function's address of the stripped DLL, which turns the
  `nv50hal+offset` of a FAULT line into a function (not installed).

## Settled questions

The questions of the toolchain's first evaluation, numbered because code
and documents cite them by number. Each states its answer; the one still
open (6) is carried in `docs/open-points.md`.

1. **Does Win98 SE accept a DLL whose TLS directory has no callbacks, and
   does it reject subsystem versions above 4.0?** Answered 2026-11-01 in
   the VM (`make -C tools/win98 hello-test`, HELLO.EXE writes D:\HELLO.TXT):
   on Windows 4.10.2222 A a DLL with a TLS directory and 0 callbacks loads
   and runs like the plain one (so the audit's "no TLS directory" is policy,
   not a load failure: static TLS in a LoadLibrary'd DLL still does not work
   before Vista); a DLL with subsystem/OS version 5.0 fails LoadLibrary with
   GetLastError 31. The audit's subsystem <= 4.0 rule is necessary.
2. **Is `msvcrt.dll` acceptable for nv50hal.dll, or should it follow
   vmhal9x to `-nostdlib` + nocrt?** (DDRAW loads the HAL into every
   DirectDraw process; msvcrt is a system DLL on 98 SE, so the choice is
   about robustness, not availability.) Answered 2026-11-03: no. An
   msvcrt import in the shared-arena HAL hung Windows when a second
   Direct3D process started (the correction above); the HAL links
   `-nodefaultlibs` with its own `crt.c`.
3. **pb.h in the 16-bit driver (near pointers, above).** Answered
   2026-11-01: nv50.drv links `pushbuf/pb.c` itself, 16-bit with far
   pointers and a DPMI selector for each of the pushbuffer, IB ring,
   control page and fence page (`docs/hw/history.md` 2026-11-01); the
   traps of that path are in "16-bit code that talks to the GPU" above.
4. **`fixlink -vxd32` and `-shared` are needed but are not in our tree.**
   `-vxd32` and `-40`: `tools/gen/w9xfix.py` (byte-identical results,
   "nv50core.vxd: build recipe" above). `-shared`: `w9xfix.py shared` / `check-shared` (2026-11-02), used by
   hal32/Makefile; nv50hal.dll at 0xB0100000 loads and works under
   DirectDraw (docs/ddi/runtime.md section 2).
5. **Does the hello DLL run on Win98?** Yes (2026-11-01): built
   with the recipe above it loads on Win98 SE, its exports resolve, the
   libgcc 64-bit division, x87 float, msvcrt heap and memcpy work, and
   FreeLibrary succeeds (`tools/win98/hello/loader.c`). MinGW picked image
   bases 0x6e840000/0x64280000 (private arena); the HAL takes
   `--image-base` above 0x80000000 (shared arena) as vmhal9x does:
   0xB0100000 (question 4).
6. **Open.** Should the recipe pin `-D__MSVCRT_VERSION__=0x600` so the
   MinGW-w64 headers declare only what Win98 SE's msvcrt.dll (6.x, VC6
   era) provides, instead of the default 0x700 (`_mingw.h` in mingw-w64
   11.0.1 when neither `__CRTDLL__` nor `_UCRT` is set)? It would turn some post-VC6
   CRT calls into compile errors rather than import-audit failures. Not
   tried; to decide with the real msvcrt export list in hand. Since then
   the HAL links no msvcrt at all (question 2), so the question concerns
   only guest tools that import msvcrt (gdibench); on the host's
   mingw-w64 13.0.0 the default already reads 0x600 (2026-11-01, table at
   the top).
7. **Report the `__segname("_TEXT")` load failure to JHRobotics/vmdisp9x?**
   Written up in `issues/` (CLAUDE.md conventions); nothing in our tree
   depends on it.

## SSE2

The 32-bit HAL (nv50hal.dll) is built with `-march=pentium4 -msse2
-mfpmath=sse -mtune=generic`: every CPU on a PCIe board (Pentium 4/D,
Celeron D, Pentium M, Athlon 64, Sempron 754/939/AM2) has SSE2; SSE3 is
not assumed (Northwood, early Athlon 64 lack it). Only ring-3 code may use
XMM: Win98 SE saves the XMM registers and MXCSR per thread
(`tools/win98/xmmtest`: 4 threads x 4000 switches, no change, VM with
`-cpu pentium3,+sse2`, 2026-11-09). The OpenGL ICD (nv50gl.dll) is built
with the same flags. The VxD (ring 0, no save of the XMM state) and the
16-bit nv50.drv stay x87/integer; core/ and shader/ stay portable C (rule
2), so SIMD intrinsics belong only in HAL-specific files. `DllMain` and its
CPUID check are built `target("no-sse,fpmath=387")`: on a CPU without
SSE2 the DLL refuses to load with "this CPU has no SSE2" on port 0xE9 and
DirectDraw runs unaccelerated (checked with `-cpu pentium3`). The HAL
inherits the application's MXCSR instead of its x87 control word; nothing
in it depends on the rounding mode.
