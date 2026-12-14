# Windows 98 toolchain

Here you find how Windows 98 binaries are built from Linux with Open
Watcom 2 and MinGW-w64: the recipes that work, the C subset both
compilers accept, and the pitfalls each recipe avoids. The make targets
and the flags as the build passes them are in [build.md](build.md).
`make watcom-check` and `make mingw-check` (both part of `make test`)
keep the facts here true, and each prints `SKIP` without its compiler.
A rule cited by number is one of [CONTRIBUTING.md](../CONTRIBUTING.md)
"What the code relies on".

In this document:

- the versions the facts hold for, and vmdisp9x as a quick check of a
  new Open Watcom,
- Open Watcom: the portable subset, its warnings, the api.h layout, the
  VxD's recipe and the 16-bit driver's recipe and traps,
- MinGW: the DLL recipe, the import audit, structured exceptions
  without `__try`, SSE2,
- GNU make's wildcard and reproducible kits.

## Versions

| Tool | Version | Used for |
| --- | --- | --- |
| Open Watcom | 2.0 beta, `ow-snapshot.tar.xz` of the release `2026-11-01-Build` in the build image (binaries dated "Nov 1 2026"). The host's "Current-build" snapshot dated "Oct 31 2026" gives the same code | `nv50core.vxd`, `nv50.drv`, the Win16 and DOS tools |
| MinGW-w64 | GCC 13.2.0 (`13-win32`, package `gcc-mingw-w64-i686-win32` 13.2.0-6ubuntu1+26.1), binutils 2.45.90, runtime 13.0.0, default CRT msvcrt (`__MSVCRT_VERSION__` 0x600) | `nv50hal.dll`, `nv50gl.dll`, `nv50cpl.dll`, `tools/win98` |
| Host | GCC 15.2.0, make 4.4.1, Python 3.14.4 (Ubuntu 26.04) | `nv50tool`, the tests, the ABI column |

The build image (`docker/Dockerfile`) and a host with Ubuntu 26.04's
packages have these versions, and envytools @ f102b82 builds with them.
`make test` and the cross-checks pass with them (build.md
"Cross-checks"). The facts were first measured with Ubuntu 24.04's
packages (mingw-w64 runtime 11.0.1) and hold with both.

The kit of `make baremetal` from the image and from the host, at one
commit and one `SOURCE_DATE_EPOCH`, is byte for byte the same in every
file but three (`cmp`, 2026-12-12):

- `NV50.DRV`, in the time stamp of its version resource ("16-bit
  version resources" below),
- `VERSION.TXT`, in the build time, which the image writes in UTC,
- `BENCH\GLTEST.EXE`, in the order of its code when the host builds in
  `en_US.UTF-8` ("GNU make's wildcard follows the locale" below).

### vmdisp9x as a check of a new Open Watcom

vmdisp9x, whose 16-bit driver nv50.drv started from, builds unchanged
with Open Watcom 2 on Linux. That makes it a quick check of a new
snapshot. Copy `ref/vmdisp9x` out of `ref/`, clone its `fixlink`
submodule (JHRobotics/fixlink @ c1fd1d2) into the copy, then:

    export WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH INCLUDE=/opt/watcom/h
    cd <copy>/vmdisp9x && wmake -h

It exits 0 in about a second with one warning (`vxd_vesa.c(327): W106
Constant out of range`) and four drivers and four VxDs, byte-identical
across rebuilds. It needs wmake and `INCLUDE` set (build.md "The
Windows 98 side"). **Its 16-bit drivers do not load on
Windows 98**: "16-bit NE fixups" below.

## Open Watcom: the portable subset, with evidence

Every row is a probe in `tools/gen/watcom_probes/`, compiled by `make
watcom-check` with the VxD flags (wcc386, `-zastd=c99`) and the nv50.drv
flags (wcc, default C89 mode). A changed fact fails the check.

| Construct | wcc386 (VxD) | wcc (16-bit) | Probe |
| --- | --- | --- | --- |
| `//` comments, also in headers | ok | ok | line_comment |
| designated initialisers (`.a =`, `[2] =`, `.in.b =`, out of order, data verified) | ok | ok | designated_init |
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
| predefined OS macros | `__LINUX__`/`__UNIX__` on a Linux host unless `-bt=` is given. `-bt=nt` defines `_WIN32`, `-bt=windows` `__WINDOWS__`/`__WINDOWS_386__` (Win386 extender), `-bt=vxd` only `__VXD__` | `-bt=windows`: `__WINDOWS__` | host_macro |

What follows from it:

- **The real limits** are VLAs, compound literals, `_Static_assert` and
  non-constant local aggregate initialisers, which rule 2 names.
- **Watcom builds of `core/` need `-zastd=c99`**, since GCC code mixes
  declarations and statements. The headers nv50.drv includes are
  compiled in C89 mode, because the 16-bit flags pass no `-zastd=c99`,
  and watcom-check compiles them that way.
- **`char` is unsigned** under both Watcom compilers. Use `s8`/`u8`
  wherever the sign matters (a point for review: no check catches it).
- **api.h structures hold no enums**, since an enum's size depends on
  `-ei` and on 16 or 32 bits. `abi_layout.py` rejects any api.h member
  that is not u8..u64, s8..s64, gpu_addr or an earlier api.h struct.
- **The VxD needs Watcom's 64-bit helpers**: linked with `option
  nodefaultlibs`, the core leaves `__U8LS`, `__U8RS`, `__U8M`
  undefined. `vxd/Makefile` links `$(%WATCOM)/lib386/nt/clib3s.lib`, of
  which only the modules `i8d`, `i8m` and `i8s` come in. They import
  nothing and export exactly `__U8M __I8M __U8LS __I8LS __U8RS __I8RS
  __U8D __I8D`. watcom-check step 7 checks the map, and the core's
  objects may import only these eight and the `os_*` functions of
  `core/os/os.h`.
- **The flags.** The VxD check adds `-zl -zastd=c99 -bt=vxd -we -wcd=303
  -fr` to vmdisp9x's VxD flags (the comment in `watcom_check.py`).
  `-bt=vxd` defines only `__VXD__`: it keeps `__LINUX__` out of a VxD
  built on Linux without the Win386 extender target that `-bt=windows`
  means for wcc386. nv50.drv keeps `-bt=windows`. `-fr` stops Watcom
  writing `.err` files. Since the OS macros depend on the compiler and
  its target, portable code tests only `NV50_HOST_LINUX`, `__WATCOMC__`,
  `__386__` and `__MINGW32__`.

### Warnings are errors for core/ and pushbuf/

watcom-check compiles `core/` and `pushbuf/` with `-wx -we` (all
warnings, fatal, only W303 "parameter not referenced" off, matching
GCC's `-Wno-unused-parameter`). GCC with `-Wall -Wextra` misses several
of these, so code that is clean on Linux can fail here:

| Warning | Typical trigger | Usual fix |
| --- | --- | --- |
| W200 "'x' has been referenced but never assigned a value" | `u32 x; ... return x;` on a path where nothing assigns it | initialise at the declaration |
| W201 "Unreachable code" | a statement after `return` or `goto`, or `if (0) ...` from a debug macro that expands to a constant | delete the dead statement, and make debug switches `#if`, not `if` |
| W124 "Comparison result always 0/1" | `u8 c; c > 300`, range checks against a narrower type | compare in the right type or drop the test |
| W136 "Comparison equivalent to 'unsigned == 0'" | `u32 n; n <= 0` | write `n == 0` |
| W135 "Shift amount too large" | `1ul << 32` on a 32-bit type | shift a `u64` (`(u64)1 << 32`) |
| W139 "Divisor for modulo or division operation is zero" | a constant-folded `/ 0`, e.g. a macro with a zero argument | guard the division |
| W202 "Symbol has been defined, but not referenced" | an unused local variable, or an unused **non-inline** `static` function | delete it, or make a header helper `static __inline` (unused inline statics do not warn) |

**shader/ is compiled with `-wx` but without `-we`.** Only MinGW builds
it into a shipped binary, and Watcom compiles it to hold it to the
subset of rule 2. Language errors still fail the check, and Watcom-only
warnings in `shader/` print as notes, so they do not block shader work.

`tools/gen/check_portable.py` (every `make test`, no Watcom needed)
carries a regex version of each limit plus the core-only rules (no C
library calls or headers, no floating point), each naming its probe.

## api.h ABI: one layout under four compilers

`tools/gen/abi_layout.py` parses `api.h`, generates a C file whose only
content is a constant table (sizeof of every struct, offsetof and sizeof
of every member), compiles it with each compiler and reads the table
back out of the object file: ELF and COFF directly, Watcom OMF by
reassembling LEDATA records. Nothing has to run on the target.

**Why it exists**: wcc386 and MinGW align a u64 to 8 bytes, wcc
(16-bit, `-zp2`) to 2. api.h version 1 therefore had a different layout
under wcc, until explicit padding fixed it in version 2. The rule api.h
states, and `abi_layout.py` enforces on the host GCC column (so it holds
even when a compiler is missing): every u64 member at an offset multiple
of 8, and every struct that contains a u64 with a size that is a
multiple of 8. Structs of u32 only may be any multiple of 4. The parser
rejects unions, anonymous or nested struct definitions and anything
between `}` and `;`, so nothing escapes the check silently. The layout
is identical across host GCC (x86-64), MinGW i686, wcc386, wcc386
`-zp1`, wcc and wcc `-zp1`, so it does not depend on packing: 40
structs, 550 values at api.h version 9 (2026-11-14).

## The 16-bit headers

`types.h`, `api.h`, `pushbuf/pb.h` and `pushbuf/nv50_classes.h` compile
with wcc in the nv50.drv mode (C89, small model, `-zW`, warnings as
errors) and also in the medium, compact and large models. In the small
model `struct pb`'s pointers are 2-byte near pointers, so pb.h's inline
writers can address one 64 KB segment, not a 256 KB pushbuffer through a
flat selector. nv50.drv therefore links `pushbuf/pb.c` with far pointers
and a DPMI selector for each of the pushbuffer, IB ring, control page
and fence page. `u32` is `unsigned long` in 16-bit code, so a 16-bit
printf needs `%lu`/`%lx`.

## nv50core.vxd: build recipe that loads

What `vxd/Makefile` does, each part shown to work by the VxD loading on
Windows 98 SE (2026-11-01):

- **GNU make drives wcc386 and wlink directly**, without wmake. The
  compiler flags are `watcom_check.py`'s `VXD_FLAGS` (the ones the
  portable core is proven with), `-bt=vxd`, `-6s` stack calling
  convention.
- **wlink:** `system win_vxd dynamic`, `option nodefaultlibs`, every
  segment `PRELOAD NONDISCARDABLE`, `export NV50CORE_DDB.1`, and
  `library $WATCOM/lib386/nt/clib3s.lib` for the 64-bit helpers only.
- **Post-link fix: `tools/gen/w9xfix.py vxd`**, in place of vmdisp9x's
  `fixlink -vxd32`: every LE object gets the EXECUTABLE flag and
  relocation base 0. Without it the VxD does not load. On vmdisp9x's
  vesamini.vxd its output is byte-identical to fixlink's, and
  `w9xfix.py expver` likewise to `fixlink -40` on an NE file, so the
  tree carries no fixlink.
- **The DDB need not be first**, whatever a comment in vmdisp9x says:
  ours sits after CONST and CONST2.
- **VMM calls:** register services are `#pragma aux` byte sequences
  (`CD 20 svc dev`), C-convention services naked `__cdecl` functions
  whose body is the dynalink in jump form (`int 20h; dw 0x8000+svc; dw
  1`, `vxd/vmm9x.c`), so VMM returns straight to our caller.
  `_PageAllocate`'s EDX:EAX result comes back as an `unsigned long
  long`. The control procedure is a naked wrapper that pushes EAX..EDI
  for a `__cdecl` C function and turns its result into the carry flag.
- **Dynamic loading for development:** `CreateFile` on the VxD's path
  (`docs/ddi/runtime.md` section 13, "Dynamic loading").

## nv50.drv: build recipe

`drv16/Makefile` compiles with wcc, small model, `-zu` (SS != DS, since
the driver is called on other stacks) and C89 mode, and links `system
windows dll initglobal` with entry `DriverInit_`. The DIB engine's
import library is built from a text list (`wlib -b -q -n -fo -ii
@ddi16/dibeng.lbc`). `library clibs.lib` brings only the integer helper
modules i4d, i4m, i8d086, i8ls086, i8m086 and u8rs086 (the linker map,
2026-12-08). After wlink: `wrc` binds the resources, `w9xfix.py expver
4.0` sets the expected Windows version (what `fixlink -40` does), and
`check_ne.py check --min-expver 4.0` audits the result ("16-bit NE
fixups").

## 16-bit inline assembly (Open Watcom 2.0 wcc)

- With Watcom's default 16-bit register calling convention, function
  parameters live in registers (DX:AX for a `u32`), and an `_asm` block
  that names one fails with "E1156: Assembler error: 'Operand is
  expected'", reported at the function's first line. Copy them to
  statics (or locals the compiler keeps in memory) first.
- `seg` (and other assembler operators) cannot be C variable names used
  in `_asm`: the same error.
- 32-bit registers need `-3` (or higher) and no `.386` directive inside
  `_asm` (a syntax error there).

## 16-bit NE fixups

**Open Watcom 2 builds NE modules that Windows 98 refuses from
vmdisp9x's source** (vmdisp9x builds with Open Watcom 1.9). vmdisp9x's
`init.c` locks its code segment with

```
extern char __based( __segname( "_TEXT" ) ) *pText;
GlobalSmartPageLock( (__segment)pText );
```

wcc gives `__segname("_TEXT")` in that data-pointer context a second,
empty `_TEXT` segment, which wlink leaves out of the NE segment table
while it keeps the SEGMENT fixup to it. KERNEL's LoadModule then fails
before the entry point runs: BOOTLOG.TXT shows `LoadFail = vesamini.drv
Failure code is 0000`, a debug build prints nothing, and Windows falls
back to VGA (`docs/ddi/runtime.md` sections 12 and 13). It looks like a
card problem and is not: with that one fixup retargeted to segment 1,
vesamini.drv loads and runs on the card (2026-11-01).

So drv16 keeps to this:

- No `__segname()`-based pointers. The code selector comes from a far
  function pointer (`(void (__far *)(void))DriverInit`, high word),
  which links to a valid fixup.
- Every .drv the build makes goes through `tools/gen/check_ne.py check`
  (dangling segment fixups, module indexes, fixup chains, entry table,
  `--min-expver 4.0`). `check_ne.py dump` lists the segments and
  fixups.
- `make watcom-check` step 6 links both idioms with the drv16 recipe and
  expects check_ne to flag the `__segname` one and pass the far-function
  one. If a Watcom update stops emitting the dangling fixup, that step
  fails and this section needs revising.

## 16-bit version resources

**wrc writes a string value of a 16-bit VERSIONINFO rounded down to an
even number of bytes, while the value's length counts the NUL.** A
string can therefore lose its NUL, the block's length then says 4 bytes
more than its data, and every block after it sits where the lengths do
not say. Windows 98's VERSION.DLL then finds no version: Explorer shows
no Version tab and dxdiag's "Driver Version" is empty (the VM,
2026-12-03). Whether a string loses its NUL depends on the bytes wrc
writes, not on its length alone ("0.10.0" keeps it).

So: `drv16/res/display.rcv` gives a string an explicit `"\0"` where
needed, and `tools/gen/check_ne.py check` walks the version resource of
every .drv the build makes and fails when a string value does not end in
its NUL. With it, Explorer shows the Version tab and dxdiag shows
"0.09.0000.0000" for 0.9.0.0.

**wrc stamps the fixed part with the time it runs.** `VS_FIXEDFILEINFO`'s
`dwFileDateLS` holds the Unix time of the `wrc -r` run, whatever
`SOURCE_DATE_EPOCH` says, so two builds of nv50.drv from the same
sources differ in those four bytes (`cmp -l`, 2026-12-08).

## 16-bit code that talks to the GPU (nv50.drv)

Four traps of linking pushbuf/pb.c into nv50.drv (wcc, small model,
`-zu`), each hit on the card. `make watcom-check` compiles pb.c and
pb_nv50.c 16-bit with warnings as errors, but the first two are runtime
traps no compiler catches.

- **A `u32` load or store is two 16-bit accesses.** wcc with `-6` still
  splits `*(volatile u32 __far *)p = v` into `mov es:[bx],cx` / `mov
  es:2[bx],dx`. The GPU's channel control area wants 32-bit accesses
  only, and split IB_PUT stores hang the pusher (`docs/hw/bringup.md`
  "The channel control area (USER_DMA)"). pb.h's `PB_RD32`/`PB_WR32`
  are one `mov eax, es:[bx]` / `mov es:[bx], edx` in 16-bit builds
  (`#pragma aux` with `.386`, which is allowed there, unlike inside
  `_asm`). Use them for every register access and every word the GPU
  reads or writes (ring, IB, fence page). A split fence read can also
  tear when the sequence number crosses 0xFFFF.
- **Code that runs at interrupt time leaves the 32-bit register state
  as it found it.** USER calls the cursor entry points from the mouse
  and timer interrupts, and nothing saves the upper halves of EAX..EDI
  (`docs/ddi/runtime.md` section 11, `drv16/design.md` section 3).
  PB_RD32/PB_WR32 therefore work in ECX between `push ecx` and `pop
  ecx`, and touch only AX and DX. `wdis` over accel.obj, pb.obj and
  pb_nv50.obj shows no other 32-bit register use. Keep it so, and keep
  VxD calls out of the interrupt-time paths.
- **`&local` is not a near pointer.** With `-zu` the address of a local
  is SS-relative. Passing it where a near pointer is expected truncates
  it (W112 "Pointer truncated"). Pass by value, or declare the
  parameter `FAR`.
- **`[esp]` is not the stack top.** pb.c's 32-bit write barrier `lock or
  dword ptr [esp], 0` uses all of ESP, whose upper half is undefined in
  16-bit code: fatal exception 0B in nv50.drv. The 16-bit build locks a
  word in DS instead.

## 16-bit driver logging

nv50.drv's debug build logs with vmdisp9x's `dbgprint.c`, changed to
write port 0xE9 with no UART setup or LSR polling, which QEMU's
debugcon catches (`docs/environment.md` 5.9). Where each part logs in
the VM and on a PC is in `vxd/design.md` "Logging". nv50.drv's DGROUP
moves in linear memory after DriverInit, so the driver keeps no log
buffer's linear address (`docs/ddi/runtime.md` section 11).

## MinGW DLL recipe and import findings

The probe DLL `tools/win98/hellodll/` (GET_INFO over `DeviceIoControl`,
msvcrt `malloc`/`free`, a 64-bit division, x87 float and a 256-byte
struct copy) holds the recipe. Build: `make -C tools/win98 hellodll`,
audit: `make mingw-check`.

    i686-w64-mingw32-gcc -O2 -march=i686 -mno-sse -mfpmath=387 -fno-asynchronous-unwind-tables \
        -std=c99 -Wall -Wextra \
        -I../../core/include -shared -nostartfiles -static-libgcc -Wl,-e,_DllMain@12 \
        -Wl,--disable-dynamicbase,--disable-nxcompat,--subsystem,windows -s \
        hellodll/hellodll.c hellodll/hellodll.def -o hellodll.dll

The result imports only KERNEL32 and msvcrt (malloc, free), has no TLS
directory, subsystem and OS version 4.0 and a `.reloc` section.
`__udivdi3` comes statically from libgcc. Exports come from the `.def`
only: with `__declspec(dllexport)` as well, the decorated `Name@N`
forms are exported too.

Pitfalls the recipe avoids:

- **MinGW's default DLL startup** (`-shared` without `-nostartfiles`)
  brings a TLS directory with 2 callbacks (`tlssup`) and imports of its
  own (`dllcrt2.o`, `crtbegin.o`, the pseudo-relocations, `tlsthrd.o`).
  Static TLS in a DLL loaded with LoadLibrary does not work before
  Vista, so the recipe uses `-nostartfiles`.
- **`-nostartfiles` does not drop the default libraries.** The gcc
  driver still adds `-lmingwex -lmsvcrt`, so a call GCC emits on its own
  (memset to zero a large struct, memcmp for a struct compare) binds to
  msvcrt.dll although the source names none. For a DLL in the shared
  arena that is a crash: msvcrt.dll is per process, and an msvcrt import
  in the HAL hung Windows when a second Direct3D process started
  (`docs/ddi/runtime.md` section 10 says which DLLs a shared-arena DLL
  may import). The HAL and the ICD therefore link `-nodefaultlibs` and
  get memset, memcpy, memmove and memcmp from `hal32/crt.c`, compiled
  with `no-tree-loop-distribute-patterns` so GCC does not turn the loops
  back into calls to themselves.
- **The win32 thread model compiler.** The `-posix` variant links
  winpthreads, whose imports are not audited (build.md "Requirements").

What `hal32/Makefile` adds: its own `DllMain`, `.def` exports, image base
0xB0100000 (above 0x80000000, the shared arena), every section shared
with `w9xfix.py shared` (checked by `check-shared`), and an import check
with `--only-dlls kernel32.dll,user32.dll,advapi32.dll` (ADVAPI32 for
the PsDebug registry value: it is in the shared arena on Windows 98 SE).
That is how JHRobotics' vmhal9x links its DirectDraw HAL, with fixlink
`-shared` and its own CRT-free library, and nv50hal.dll at 0xB0100000
loads and works under DirectDraw (2026-11-02, `docs/ddi/runtime.md`
section 2). `shader/ir/ir.c` uses `calloc`/`realloc`/`free`, which
`crt.c` supplies over `HeapAlloc` on the process heap: `shader/` is not
ring-0 code.

The guest tools that import msvcrt (gdibench) rely on the import audit.
mingw-w64 13.0.0's headers default `__MSVCRT_VERSION__` to 0x600, the
VC6-era msvcrt of Windows 98 SE, where 11.0.1's defaulted to 0x700.
Pinning `-D__MSVCRT_VERSION__=0x600` would turn post-VC6 CRT calls into
compile errors (docs/open-points.md).

### Load tests on Windows 98 SE

`make -C tools/win98 hello-test` builds the probe DLL, a variant with a
TLS directory without callbacks, one with subsystem and OS version 5.0,
and a loader that writes `D:\HELLO.TXT` (`tools/win98/hello/loader.c`).
In the VM (2026-11-01):

- the probe DLL loads, its exports resolve, the libgcc 64-bit division,
  x87 float, msvcrt heap and memcpy work, and FreeLibrary succeeds.
  MinGW picks an image base in the private arena (0x6e840000,
  0x64280000),
- a TLS directory with 0 callbacks loads, so the audit's "no TLS
  directory" is policy,
- subsystem and OS version 5.0 does not load, so the audit's limit of
  4.0 is necessary (`docs/ddi/runtime.md` section 10, "DLL loading").

### Import audit tool

`tools/gen/check_imports.py` reads PE files directly (import,
delay-import, export and TLS directories per the PE/COFF
specification):

    check_imports.py imports X.dll        # "DLL NAME" per import
    check_imports.py exports KERNEL32.DLL # every exported name, then "#ordinal"
    check_imports.py check X.dll --exports DIR --deny FILE

`check` fails on an import missing from `DIR/<dll>.txt` (a DLL without a
list fails too), on a denylisted import, on a TLS directory, and on a
subsystem version above 4.0.

**The export lists** `tools/win98/exports/win98se/*.txt` come from the
VM's own DLLs (Windows 98 SE via QuickInstall "Patched, Stock
Installation", plus DirectX 9.0c) and, for `ole32.txt`, from the test
PC's OLE32.DLL. The DLLs' versions are in `docs/ddi/runtime.md` section
1, and what Windows 98 SE's DLLs lack that is easy to hit in its section
10, "DLL loading". To make a list, copy the DLL out of the guest
(`tools/vm/vmget.sh`, with the guest shut down), then:

```
for d in kernel32 user32 gdi32 advapi32 msvcrt ddraw; do
    python3 -I tools/gen/check_imports.py exports $d.dll > tools/win98/exports/win98se/$d.txt
done
```

Commit the lists, not the DLLs: the lists are interface facts. A
header guard in MinGW's headers is no evidence that Windows 98 lacks a
function: `GetErrorMode`, declared for Vista, is in Windows 98 SE's
KERNEL32.

## Structured-exception frames without `__try`

MinGW's GCC has no `__try`/`__except` for 32-bit code. nv50hal.dll links
its own frame (`hal32/design.md` section 4):

- **The frame is a top-level `__asm__` in a C file**
  (`hal32/seh.h` `SEH_TRAMPOLINE_ASM`, instantiated in `hal32/guard.c`
  and `tools/win98/sehtest`). The symbols carry MinGW's leading
  underscore (`_hal_guard_run`), and the handler is an ordinary cdecl C
  function `int h(EXCEPTION_RECORD *, void *frame, CONTEXT *, void *)`
  whose address the trampoline stores into the registration record at
  `fs:[0]`. Windows 98 SE takes such a frame as it is
  (`docs/ddi/runtime.md` section 10).
- **`RtlUnwind` is KERNEL32's** (`_RtlUnwind@16` in MinGW's
  `libkernel32.a`, in Win98 SE's export list) and keeps only ESP and
  EBP, so called from C it breaks GCC's callee-saved registers (EBX, ESI
  and EDI come back as KERNEL32 had them). `SEH_UNWIND_ASM` saves them
  around the call, as Microsoft's `__global_unwind2` does.
- **The x87 state after a fault**: the resume path runs `fnclex` and
  `emms` (all tags empty, the control word kept). With two values left
  on the x87 stack by the faulting code, 8 loads afterwards sum right
  (sehtest case 10). `emms` needs MMX, which every SSE2 CPU has.
- **The map file survives `-s`**: `-Wl,-Map,build/win98/hal32/nv50hal.map`
  lists every function's address of the stripped DLL, which turns the
  `nv50hal+offset` of a FAULT line into a function.

## SSE2

The 32-bit HAL (nv50hal.dll) and the OpenGL ICD (nv50gl.dll) are built
with `-march=pentium4 -msse2 -mfpmath=sse -mtune=generic`: every CPU on
a PCIe board (Pentium 4/D, Celeron D, Pentium M, Athlon 64, Sempron
754/939/AM2) has SSE2. SSE3 is not assumed (Northwood and early Athlon
64 lack it). Only ring-3 code uses XMM, because Windows 98 SE saves the
XMM registers and MXCSR per thread (`docs/ddi/runtime.md` section 10)
but nothing saves them around ring-0 code. The VxD and the 16-bit
nv50.drv stay x87 and integer. core/ and shader/ stay portable C (rule
2), so SIMD intrinsics belong only in HAL-specific files.

nv50hal.dll's `DllMain` and its CPUID check are built
`target("no-sse,fpmath=387")`: on a CPU without SSE2 the DLL refuses to
load with "this CPU has no SSE2" on port 0xE9, and DirectDraw runs
unaccelerated (checked with `-cpu pentium3`). nv50gl.dll has no such
check ([open-points.md](open-points.md) "OpenGL"). The HAL inherits the application's MXCSR instead of
its x87 control word, and nothing in it depends on the rounding mode.

## GNU make's wildcard follows the locale

**`$(wildcard)` returns its files in the locale's collation order**
(GNU make 4.4.1, through glob(3)). Where a wildcard gives a link's
source list, the locale decides the order of the code in the binary. In
`en_US.UTF-8`, which ignores punctuation at first, `scenes_attrib.c`
comes before `scenes.c`. In the C locale, the build image's, `scenes.c`
comes first. `GLTEST.EXE` (`tools/win98/Makefile`'s `GLTEST_SCENES`)
then differs in 329967 bytes between the two (2026-12-12). The other
wildcards of `hal32/` and `gl32/` give the same order in both locales
today, and `vxd/` and `drv16/` name their sources one by one.

So build a kit you want to compare with a CI build with `LC_ALL=C`.
Wrapping each source wildcard in `$(sort)`, which orders by bytes, would
make the order the C locale's on any machine and leaves the two DLLs as
they are (tried on the host and in the image, 2026-12-12).
