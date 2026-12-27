#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""watcom_check.py - keep the Open Watcom facts in docs/toolchain.md true.

Run from the repository root (make watcom-check does). Steps:

  1. probes   compile every tools/gen/watcom_probes/*.c with the VxD flags
              (wcc386) and the 16-bit driver flags (wcc) and compare the
              result with the "expect:" line in the file; "ext:" lists the
              runtime helpers the VxD object must import. A Watcom update
              that changes a fact fails here, not in a driver build.
  2. vxd      compile the portable sources (core/, shader/, pushbuf/) with
              wcc386 and the VxD flags, warnings as errors.
  3. imports  the core objects may import only os_* functions declared in
              core/os/os.h and the 64-bit helpers of clib3s's i8 modules;
              the VxD links with "option nodefaultlibs" and has no C library.
  4. drv16    compile the headers nv50.drv shares (types.h, api.h, pb.h,
              nv50_classes.h) with wcc in the vmdisp9x 16-bit mode (C89 plus
              Watcom extensions, small model, -zW), warnings as errors; the
              same for its DDI headers (drv16/ddi16, after <windows.h>), in
              the small and large model and at -zp4, with the key structure
              sizes asserted (the full diff is make drv16-check, needs ref/).
  5. abi      tools/gen/abi_layout.py over api.h for host GCC, MinGW i686,
              wcc386 and wcc (each Watcom also at -zp1, to show the layout
              does not depend on packing); all must be identical.
  6. ne       link two minimal 16-bit DLLs with nv50.drv's recipe (wlink
              system windows dll) and audit them with check_ne.py: the
              vmdisp9x idiom `__based(__segname("_TEXT"))` must produce the
              dangling segment fixup that kept vesamini.drv from loading
              (docs/toolchain.md "16-bit NE fixups"), the far-function-pointer
              replacement must be clean.
  7. link     build nv50core.vxd (vxd/Makefile) and check the result: LE
              objects executable at base 0 (w9xfix.py check-vxd), the DDB
              exported, and nothing from clib3s but the 64-bit helpers.
  8. run      the self-contained core unit tests in RUN_TESTS, built with
              wcc386 for Linux (-bt=linux, Watcom's own C library) and run:
              the logic the VxD runs, tested as its compiler builds it. The
              card-information report (tools/cardinfo) is one of them: the
              code NV50INFO.EXE runs under DOS/32A.
  9. dos      the card-information report's portable files compiled with
              wcc386 for DOS (-bt=dos, as NV50INFO.EXE builds them),
              warnings as errors.

Watcom is found through $WATCOM, else /opt/watcom. When neither holds a
Linux wcc386, the check prints SKIP and exits 0, so `make test` works on a
machine without it. MinGW missing only drops that column from step 5.
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True   # no __pycache__ in the source tree
sys.path.insert(0, str(Path(__file__).resolve().parent))   # python -I drops the script dir
import abi_layout  # noqa: E402
import check_ne    # noqa: E402
import w9xfix      # noqa: E402

ROOT = Path.cwd()
OUT = ROOT / "build" / "watcom"
INC = ["-Icore/include", "-Icore", "-Ipushbuf", "-Ishader/include", "-Ishader", "-Itools/cardinfo"]

# nv50core.vxd: vmdisp9x's CFLAGS32 (-q -wx -s -zls -mf -fpi87 -ei -oeatxhn
# -6s -fp6 -d0), plus
#   -zl          no default-library records: the VxD links nodefaultlibs anyway
#   -zastd=c99   declarations after statements, for-loop declarations, restrict
#   -bt=vxd      defines only __VXD__; without -bt a Linux-hosted wcc386 predefines
#                __LINUX__/__UNIX__, -bt=windows selects the Win386 extender target
#                (__WINDOWS__, __WINDOWS_386__) and -bt=nt defines _WIN32
#   -we -wcd=303 warnings are errors, except "parameter not referenced"
#                (vmdisp9x disables 303 too; GCC builds use -Wno-unused-parameter)
#   -fr          no .err files (the expected-to-fail probes would leave them in cwd)
VXD_FLAGS = ["-q", "-wx", "-we", "-wcd=303", "-fr", "-s", "-zl", "-zls", "-mf", "-fpi87",
             "-ei", "-6s", "-fp6", "-oeatxhn", "-d0", "-zastd=c99", "-bt=vxd"]

# shader/ is linked only into nv50hal.dll (MinGW); Watcom compiles it solely to
# hold it to the language subset (CLAUDE.md rule 2). Errors fail the check,
# Watcom warnings there are printed but not fatal (docs/toolchain.md).
SHADER_FLAGS = [f for f in VXD_FLAGS if f != "-we"]

# nv50.drv: vmdisp9x's 16-bit CFLAGS (-q -wx -s -zu -zls -6 -fp6 -zW, small
# model, default C89 mode), plus -zl, -fr, -bt=windows (16-bit Windows, the
# right target for a .drv) and warnings as errors.
DRV16_FLAGS = ["-q", "-wx", "-we", "-wcd=303", "-fr", "-s", "-zu", "-zls", "-zl", "-6", "-fp6",
               "-zW", "-bt=windows"]

# Portable sources. Excluded: the OS layers (linux_vfio.c is Linux-only;
# win9x_vxd.c is an intentional #error until phase 2), unit tests, and the
# Linux-only shader test oracles: the CPU interpreter (shader/interp, needs
# C99 libm) and the NV50 ISA simulator (shader/backend/nv50/sim). Neither is
# ever built for Windows.
EXCLUDE_PARTS = {"tests", "os", "interp", "sim"}
SOURCE_GLOBS = ["core/**/*.c", "shader/**/*.c", "pushbuf/**/*.c"]

# Exactly the exports of modules i8m, i8s, i8d of lib386/nt/clib3s.lib, which
# import nothing (docs/toolchain.md); the VxD links them, nothing else of clib.
I64_HELPERS = {"__U8M", "__I8M", "__U8LS", "__I8LS", "__U8RS", "__I8RS", "__U8D", "__I8D"}

failures = []


def fail(msg):
    failures.append(msg)
    print(f"watcom-check: FAIL {msg}")


def find_watcom():
    for cand in (os.environ.get("WATCOM"), "/opt/watcom"):
        if cand and (Path(cand) / "binl64" / "wcc386").is_file():
            return Path(cand)
    return None


def run(cmd, env):
    r = subprocess.run(cmd, env=env, cwd=ROOT, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors="replace")
    return r.returncode, r.stdout


def watcom_env(wat):
    env = dict(os.environ)
    env["WATCOM"] = str(wat)
    env["PATH"] = f"{wat / 'binl64'}{os.pathsep}{env.get('PATH', '')}"
    env["INCLUDE"] = str(wat / "h")
    return env


def compile_w(env, cc, flags, src, obj):
    obj.parent.mkdir(parents=True, exist_ok=True)
    return run([cc] + flags + INC + [f"-fo={obj}", str(src)], env)


# ------------------------------------------------------------------ 1. probes

def check_probes(env):
    probes = sorted((ROOT / "tools/gen/watcom_probes").glob("*.c"))
    configs = {"vxd": ("wcc386", VXD_FLAGS), "drv16": ("wcc", DRV16_FLAGS)}
    for p in probes:
        head = re.sub(r"^/\* SPDX-License-Identifier: [^*]*\*/\n", "", p.read_text()).split("*/", 1)[0]
        em = re.search(r"expect:\s*vxd=(ok|fail)\s+drv16=(ok|fail)", head)
        if not em:
            fail(f"{p.name}: no 'expect: vxd=.. drv16=..' line")
            continue
        expect = {"vxd": em.group(1), "drv16": em.group(2)}
        xm = re.search(r"ext:\s*vxd=([\w,]+)", head)
        for name, (cc, flags) in configs.items():
            obj = OUT / "probes" / f"{p.stem}.{name}.obj"
            rc, log = compile_w(env, cc, flags, p, obj)
            got = "ok" if rc == 0 else "fail"
            if got != expect[name]:
                fail(f"probe {p.name} [{name}]: expected {expect[name]}, got {got}\n{log.strip()}")
                continue
            if xm and name == "vxd" and got == "ok":
                ext, _ = abi_layout.omf_symbols(obj)
                want = set(xm.group(1).split(","))
                if not want <= set(ext):
                    fail(f"probe {p.name}: expected imports {sorted(want)}, object imports {sorted(ext)}")
    print(f"watcom-check: probes: {len(probes)} facts checked against wcc386 and wcc")


# ------------------------------------------------------------------ 2./3. vxd

def portable_sources():
    srcs = set()
    for g in SOURCE_GLOBS:
        for p in ROOT.glob(g):
            rel = p.relative_to(ROOT)
            if EXCLUDE_PARTS & set(rel.parts[:-1]):
                continue
            srcs.add(rel)
    return sorted(srcs)


def os_h_functions():
    text = (ROOT / "core/os/os.h").read_text()
    return set(re.findall(r"\b(os_\w+)\s*\(", text))


def check_vxd(env):
    objs = {}
    for src in portable_sources():
        obj = OUT / "vxd" / src.with_suffix(".obj")
        flags = SHADER_FLAGS if src.parts[0] == "shader" else VXD_FLAGS
        rc, log = compile_w(env, "wcc386", flags, src, obj)
        if rc != 0:
            fail(f"wcc386 {src}:\n{log.strip()}")
        else:
            objs[src] = obj
            if log.strip():
                print(f"watcom-check: note (shader/, not fatal): {log.strip()}")
    print(f"watcom-check: vxd: {len(objs)} of {len(portable_sources())} portable files compile with wcc386")

    core = [o for s, o in objs.items() if s.parts[0] == "core"]
    defined, imported = set(), {}
    for o in core:
        ext, pub = abi_layout.omf_symbols(o)
        defined |= set(pub)
        for e in ext:
            imported.setdefault(e, []).append(o.name)
    allowed = os_h_functions() | I64_HELPERS
    bad = {e: f for e, f in imported.items() if e not in defined and e not in allowed}
    for e, f in sorted(bad.items()):
        fail(f"core imports '{e}' ({', '.join(sorted(set(f)))}): the VxD has no C library; "
             f"use an os_* function from core/os/os.h")
    helpers = sorted(e for e in imported if e in I64_HELPERS)
    print(f"watcom-check: imports: core needs os.h functions and clib3s helpers {', '.join(helpers) or 'none'}")


# ------------------------------------------------------------------ 4. drv16

DRV16_TU = """/* Generated by tools/gen/watcom_check.py: the headers nv50.drv shares. */
#include "nv50core/types.h"
#include "nv50core/api.h"
#include "pb.h"
#include "nv50_classes.h"
u32 drv16_use(struct pb *p, u64 a);
u32 drv16_use(struct pb *p, u64 a)
{
    pb_method1(p, NV50_SUBCH_2D, NV50_2D_SUBCHAN_OBJECT, NV50_HANDLE_2D);
    pb_push64(p, a);
    return pb_fence_passed(p, 3) ? (u32)sizeof(struct nv50_info) : 0;
}
"""


# drv16/ddi16: our 16-bit DDI headers. <windows.h> comes from h/win, which
# the INCLUDE of watcom_env() does not list. The sizes are the DDK's
# (verified against the references by make drv16-check); the callback
# assignment is the idiom enable.c uses for deBeginAccess.
DDI16_HEADERS = ["gdi16.h", "dibeng16.h", "valmode16.h", "minivdd16.h"]
DDI16_TU = """/* Generated by tools/gen/watcom_check.py: nv50.drv's DDI headers. */
#include <windows.h>
#include "gdi16.h"
#include "dibeng16.h"
#include "valmode16.h"
#include "minivdd16.h"
#define NV_SIZE(n, t, s) typedef char n[sizeof(t) == (s) ? 1 : -1]
NV_SIZE(nv_gdiinfo, GDIINFO, 110);
NV_SIZE(nv_dibengine, DIBENGINE, 48);
NV_SIZE(nv_fontinfo, FONTINFO, 54);
NV_SIZE(nv_textxform, TEXTXFORM, 19);
NV_SIZE(nv_drawmode, DRAWMODE, 42);
NV_SIZE(nv_physbitmap, PHYSBITMAP, 32);
NV_SIZE(nv_displayinfo, DISPLAYINFO, 50);
NV_SIZE(nv_dispvalmode, DISPVALMODE, 8);
NV_SIZE(nv_brush8, DIB_Brush8, 142);
VOID WINAPI __loadds nv_begin(LPPDEVICE d, WORD l, WORD t, WORD r, WORD b, WORD f);
VOID WINAPI __loadds nv_begin(LPPDEVICE d, WORD l, WORD t, WORD r, WORD b, WORD f)
{
    DIB_BeginAccess(d, l, t, r, b, f);
}
UINT WINAPI ValidateMode(DISPVALMODE FAR *lpValMode)
{
    return lpValMode->dvmBpp == 8 ? VALMODE_YES : VALMODE_NO_UNKNOWN;
}
void nv_setup(LPDIBENGINE e, LPGDIINFO gi);
void nv_setup(LPDIBENGINE e, LPGDIINFO gi)
{
    e->deType = TYPE_DIBENG;
    e->deFlags = MINIDRIVER | VRAM;
    e->deBeginAccess = nv_begin;
    gi->dpCaps1 = C1_COLORCURSOR | C1_REINIT_ABLE | C1_GLYPH_INDEX;
    gi->dpRaster = RC_BITBLT | RC_DIBTODEV | RC_PALETTE;
    gi->dpDCManage = DC_IgnoreDFNP;
    gi->dpMLoWin.xcoord = VDD_GET_DISPLAY_CONFIG;
}
"""


def check_drv16(env):
    tu = OUT / "drv16_headers.c"
    tu.parent.mkdir(parents=True, exist_ok=True)
    tu.write_text(DRV16_TU)
    rc, log = compile_w(env, "wcc", DRV16_FLAGS, tu, OUT / "drv16_headers.obj")
    if rc != 0:
        fail(f"wcc (16-bit) over the shared headers:\n{log.strip()}")
    else:
        print("watcom-check: drv16: types.h, api.h, pb.h, nv50_classes.h compile with wcc (16-bit, C89 mode)")

    tu = OUT / "drv16_ddi16.c"
    tu.write_text(DDI16_TU)
    wenv = dict(env, INCLUDE=f"{env['INCLUDE']}{os.pathsep}{Path(env['WATCOM']) / 'h' / 'win'}")
    before = len(failures)
    for tag, extra in (("small", []), ("large", ["-ml"]), ("zp4", ["-zp4"])):
        rc, log = run(["wcc"] + DRV16_FLAGS + extra + ["-Idrv16/ddi16", "-Ihal32/ddi",
                                                       f"-fo={OUT / f'drv16_ddi16_{tag}.obj'}", str(tu)], wenv)
        if rc != 0:
            fail(f"wcc (16-bit, {tag}) over drv16/ddi16:\n{log.strip()}")
    if len(failures) == before:
        print(f"watcom-check: drv16: ddi16 {', '.join(DDI16_HEADERS)} compile with wcc "
              "(small and large model, -zp4), DDK sizes hold")

    # nv50.drv links pushbuf/pb.c and pb_nv50.c itself (16-bit, small model,
    # SS != DS): far pointers into the channel (PB_FAR), no addresses of locals
    # passed as near pointers.
    before = len(failures)
    for src in ("pushbuf/pb.c", "pushbuf/pb_nv50.c"):
        rc, log = compile_w(env, "wcc", DRV16_FLAGS, ROOT / src, OUT / f"drv16_{Path(src).stem}.obj")
        if rc != 0:
            fail(f"wcc (16-bit) over {src}:\n{log.strip()}")
    if len(failures) == before:
        print("watcom-check: drv16: pushbuf/pb.c and pb_nv50.c compile with wcc (16-bit small model, -zu)")


# ------------------------------------------------------------------ 5. abi

def check_abi(env):
    src = OUT / "abi" / "abi_layout.c"
    src.parent.mkdir(parents=True, exist_ok=True)
    ent = abi_layout.gen(ROOT / "core/include/nv50core/api.h", src)
    names = src.with_suffix(".names")
    names.write_text("\n".join(l for l, _ in ent) + "\n")
    cols = []

    gcc = os.environ.get("CC", "gcc")
    obj = src.with_name("gcc.o")
    rc, log = run([gcc, "-std=c99", "-DNV50_HOST_LINUX=1", "-Icore/include", "-c", str(src), "-o", str(obj)], env)
    if rc:
        fail(f"{gcc} abi_layout.c:\n{log}")
    else:
        cols.append(f"gcc-host={obj}")

    mingw = shutil.which("i686-w64-mingw32-gcc")
    if mingw:
        obj = src.with_name("mingw.o")
        rc, log = run([mingw, "-std=c99", "-march=i686", "-Icore/include", "-c", str(src), "-o", str(obj)], env)
        if rc:
            fail(f"mingw abi_layout.c:\n{log}")
        else:
            cols.append(f"mingw-i686={obj}")
    else:
        print("watcom-check: abi: i686-w64-mingw32-gcc not found, MinGW column skipped")

    for tag, cc, flags in (("wcc386", "wcc386", VXD_FLAGS), ("wcc386-zp1", "wcc386", VXD_FLAGS + ["-zp1"]),
                           ("wcc16", "wcc", DRV16_FLAGS), ("wcc16-zp1", "wcc", DRV16_FLAGS + ["-zp1"])):
        obj = src.with_name(f"{tag}.obj")
        rc, log = compile_w(env, cc, flags, src, obj)
        if rc:
            fail(f"{tag} abi_layout.c:\n{log}")
        else:
            cols.append(f"{tag}={obj}")
    if abi_layout.compare(names, cols, api_h=ROOT / "core/include/nv50core/api.h"):
        fail("api.h layout differs between compilers or breaks the alignment rule (MISMATCH/ALIGN "
             "lines); add explicit padding: every u64 at an offset multiple of 8, every struct "
             "containing a u64 with sizeof a multiple of 8; bump NV50CORE_API_VERSION")


# ------------------------------------------------------------------ 6. ne

# vmdisp9x init.c takes the selector of _TEXT through a based pointer. wcc
# 2.0 gives `__segname("_TEXT")` here a second, empty _TEXT segment of class
# FAR_DATA; wlink drops the empty segment from the NE segment table but keeps
# the SEGMENT fixup to it, and KERNEL refuses the module (failure code 0).
NE_TEXT_SEGNAME = """
extern char __based( __segname( "_TEXT" ) ) *pText;
#pragma aux DriverInit parm [cx] [di] [es si]
unsigned __far DriverInit( unsigned cbHeap, unsigned hModule, char __far *lpCmdLine )
{
    (void)cbHeap; (void)hModule; (void)lpCmdLine;
    return (unsigned)(__segment)pText;
}
"""

# What drv16 does instead: the code selector from a far function pointer.
NE_FAR_FN = """
#pragma aux DriverInit parm [cx] [di] [es si]
unsigned __far DriverInit( unsigned cbHeap, unsigned hModule, char __far *lpCmdLine )
{
    void (__far *self)(void) = (void (__far *)(void))DriverInit;
    (void)cbHeap; (void)hModule; (void)lpCmdLine;
    return (unsigned)((unsigned long)self >> 16);
}
"""


def link_ne(env, name, code):
    d = OUT / "ne"
    d.mkdir(parents=True, exist_ok=True)
    src, obj, dll = d / f"{name}.c", d / f"{name}.obj", d / f"{name}.dll"
    src.write_text(code)
    rc, log = compile_w(env, "wcc", DRV16_FLAGS, src, obj)
    if rc == 0:
        rc, log = run(["wlink", "op", "quiet", "system", "windows", "dll", "initglobal", "option", "start=DriverInit_",
                       "file", str(obj), "name", str(dll), "export", "DriverInit_"], env)
    if rc != 0:
        fail(f"ne probe {name}: build failed:\n{log.strip()}")
        return None
    return check_ne.NE(dll).problems()


def check_ne_probes(env):
    bad = link_ne(env, "text_segname", NE_TEXT_SEGNAME)
    good = link_ne(env, "far_fn", NE_FAR_FN)
    if bad is None or good is None:
        return
    before = len(failures)
    if not any("is not in the segment table" in p for p in bad):
        fail("ne: __based(__segname(\"_TEXT\")) no longer leaves a dangling segment fixup; the Watcom fact "
             f"changed, update docs/toolchain.md \"16-bit NE fixups\" (check_ne: {bad})")
    if good:
        fail(f"ne: the far-function-pointer idiom drv16 uses is not clean: {good}")
    if len(failures) == before:
        print("watcom-check: ne: __segname(\"_TEXT\") still yields a dangling NE fixup; far-function idiom clean")


# ------------------------------------------------------------------ 7. link

def check_vxd_link(env):
    out = OUT / "vxd"
    rc, log = run(["make", "--no-print-directory", "-s", "-C", "vxd", f"OUT={out}", f"WATCOM={env['WATCOM']}"], env)
    if rc != 0:
        fail(f"vxd: build failed:\n{log.strip()[-3000:]}")
        return
    before = len(failures)
    vxd = out / "nv50core.vxd"
    bad = [o for o in w9xfix.le_objects(vxd.read_bytes()) if o["base"] != 0 or not o["flags"] & w9xfix.LE_OBJ_EXECUTABLE]
    if bad:
        fail(f"vxd: LE objects not fixed: {bad}")
    mp = (out / "nv50core.map").read_text(errors="replace")
    if not re.search(r"^\S+\s+NV50CORE_DDB$", mp, re.M):
        fail("vxd: NV50CORE_DDB missing from the map")
    clib = set(re.findall(r"clib3s\.lib\((\w+)\)", mp))
    if not clib <= {"i8d", "i8m", "i8s"}:
        fail(f"vxd: clib3s modules beyond the 64-bit helpers: {sorted(clib)}")
    if len(failures) == before:
        print(f"watcom-check: link: nv50core.vxd {vxd.stat().st_size} bytes, LE fixed, DDB exported, "
              f"clib3s only {sorted(clib)}")


# ------------------------------------------------------------------ 8. run

# Core unit tests that need no fake card (only the C library's stdio and
# string functions) and the core files they test.
RUN_TESTS = {"core/tests/test_logring.c": ["core/logring.c"],
             # the shadow framebuffer's bookkeeping, its random walk included
             "core/tests/test_shadowfb.c": ["core/shadowfb.c"],
             # the boards by PCI ID, as the VxD's compiler builds the table
             "core/tests/test_board.c": ["core/board.c"],
             # the context program generator against nouveau's references and golden digests:
             # the bytes the VxD's compiler makes must be GCC's (docs/hw/ctxprog.md "Cross-checks")
             "core/tests/test_ctxprog.c": ["core/grctx_nv50.c", "core/grctx.c", "tools/cardinfo/pkg.c",
                                           "core/tests/ctxprog/gr_ctxprog_nv92_tpc8.c",
                                           "core/tests/ctxprog/gr_ctxprog_nv92_tpc7.c"],
             # the card-information report over a register table, with the core files it links
             "tools/cardinfo/tests/test_cardinfo.c": ["tools/cardinfo/report.c", "tools/cardinfo/biosinfo.c",
                                                      "tools/cardinfo/pkg.c", "tools/cardinfo/core_os.c",
                                                      "core/clk.c", "core/therm.c", "core/bios/tables.c",
                                                      "core/bios/init.c", "core/bios/devinit.c", "core/disp/i2c.c",
                                                      "core/grctx_nv50.c", "core/grctx.c", "core/board.c"]}
RUN_FLAGS = ["-q", "-wx", "-we", "-wcd=303", "-fr", "-zastd=c99", "-bt=linux"]
# The core's files are compiled as the VxD compiles them, but for its target,
# its stack calling convention and its library: the same optimisation, enum
# size, CPU and no stack checks (VXD_FLAGS' -oeatxhn -ei -6 -s).
RUN_CORE_FLAGS = RUN_FLAGS + ["-oeatxhn", "-ei", "-6r", "-s"]


def check_run(env):
    lenv = dict(env, INCLUDE=str(Path(env["WATCOM"]) / "lh"))
    for test, srcs in RUN_TESTS.items():
        before = len(failures)
        name = Path(test).stem
        objs = []
        for src in [test] + srcs:
            obj = OUT / "run" / name / (Path(src).stem + ".obj")
            flags = RUN_CORE_FLAGS if src.startswith("core/") and "/tests/" not in src else RUN_FLAGS
            rc, log = compile_w(lenv, "wcc386", flags, src, obj)
            if rc != 0:
                fail(f"wcc386 -bt=linux {src}:\n{log.strip()}")
            objs.append(obj)
        if len(failures) != before:
            continue
        exe = OUT / "run" / name / name
        cmd = ["wlink", "op", "quiet", "system", "linux", "name", str(exe)]
        for o in objs:
            cmd += ["file", str(o)]
        rc, log = run(cmd, lenv)
        if rc != 0:
            fail(f"wlink {name}:\n{log.strip()}")
            continue
        rc, log = run([str(exe)], lenv)
        if rc != 0:
            fail(f"{name} built with Open Watcom failed:\n{log.strip()}")
        else:
            print(f"watcom-check: run: {name} passes built with wcc386 for Linux")


# ------------------------------------------------------------------ 9. dos

# NV50INFO.EXE's portable part (tools/cardinfo/README.md "The backend interface"):
# wcl386 -bt=dos -l=dos32a, as tools/dos/lfbtest builds
DOS_SOURCES = ["tools/cardinfo/report.c", "tools/cardinfo/biosinfo.c", "tools/cardinfo/pkg.c",
               "tools/cardinfo/core_os.c"]
DOS_FLAGS = ["-q", "-wx", "-we", "-wcd=303", "-fr", "-zastd=c99", "-bt=dos", "-3r", "-ox"]


def check_dos(env):
    n = 0
    for src in DOS_SOURCES:
        rc, log = compile_w(env, "wcc386", DOS_FLAGS, src, OUT / "dos" / (Path(src).stem + ".obj"))
        if rc != 0:
            fail(f"wcc386 -bt=dos {src}:\n{log.strip()}")
        else:
            n += 1
    print(f"watcom-check: dos: {n} of {len(DOS_SOURCES)} card-information files compile for DOS")


def main():
    wat = find_watcom()
    if not wat:
        print("watcom-check: SKIP: Open Watcom not found ($WATCOM unset or without binl64/wcc386, "
              "and no /opt/watcom); see docs/toolchain.md")
        return 0
    env = watcom_env(wat)
    rc, banner = run(["wcc386"], env)
    ver = next((l for l in banner.splitlines() if "Version" in l), "unknown version")
    print(f"watcom-check: using {wat} ({ver.strip()})")
    check_probes(env)
    check_vxd(env)
    check_drv16(env)
    check_abi(env)
    check_ne_probes(env)
    check_vxd_link(env)
    check_run(env)
    check_dos(env)
    if failures:
        print(f"watcom-check: {len(failures)} failure(s)")
        return 1
    print("watcom-check: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
