#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests for tools/linux/glstrings.py (phase 8 G15), run by `make test`.

The fixtures are PE files built here byte by byte (PE32 and PE32+, import and
delay-import tables, an export table, a version resource, an overlay, a zip
inside the image and one after it), so the test needs nothing but Python;
when i686-w64-mingw32-gcc is installed a DLL linked by MinGW against
opengl32 is read too. Every fixture's import table is also read with
tools/gen/check_imports.py's independent parser and must agree. Files go to
build/test_glstrings/ (BUILD overrides build/).
"""
import contextlib
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(ROOT / "tools" / "gen"))
import glstrings        # noqa: E402
import check_imports    # noqa: E402

OUT = ROOT / os.environ.get("BUILD", "build") / "test_glstrings"
NAMES = glstrings.Names(glstrings.load_gl11(ROOT / "gl" / "gen" / "gl11.in"))
failed = 0
checks = 0


def expect(cond, what):
    global failed, checks
    checks += 1
    if not cond:
        failed += 1
        print(f"FAIL {what}")


def expect_eq(got, want, what):
    expect(got == want, f"{what}: got {sorted(got) if isinstance(got, (set, dict)) else got!r}, "
                        f"want {sorted(want) if isinstance(want, (set, dict)) else want!r}")


# ------------------------------------------------------------------ the PE builder

def pad(b, n):
    return b + b"\0" * (-len(b) % n)


def vs_node(key, value=b"", typ=0, children=(), vlen=None):
    """One VS_VERSIONINFO node: header, key, padding, value, padding, children."""
    b = pad(struct.pack("<HHH", 0, 0, 0) + (key + "\0").encode("utf-16-le"), 4) + value
    if children:
        b = pad(b, 4) + b"".join(pad(c, 4) for c in children)
    if vlen is None:
        vlen = len(value) // 2 if typ == 1 else len(value)
    return struct.pack("<HHH", len(b), vlen, typ) + b[6:]


def version_blob(fields, filever=(1, 2, 3, 4)):
    a, b, c, d = filever
    fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, (a << 16) | b, (c << 16) | d, (a << 16) | b,
                        (c << 16) | d, 0x3F, 0, 4, 2, 0, 0, 0)
    strs = [vs_node(k, (v + "\0").encode("utf-16-le"), 1) for k, v in fields.items()]
    table = vs_node("040904b0", b"", 1, strs)
    sfi = vs_node("StringFileInfo", b"", 1, [table])
    var = vs_node("VarFileInfo", b"", 1, [vs_node("Translation", struct.pack("<HH", 0x409, 1200), 0)])
    return vs_node("VS_VERSION_INFO", fixed, 0, [sfi, var])


class Sect:
    """The one section's contents, with RVAs (the section sits at RVA 0x1000)."""

    def __init__(self):
        self.b = bytearray()

    def rva(self):
        return 0x1000 + len(self.b)

    def put(self, data, align=4):
        while len(self.b) % align:
            self.b.append(0)
        r = self.rva()
        self.b += data
        return r


def make_pe(ascii=(), wide=(), imports=(), delay=(), exports=(), version=None, dll=True, pe64=False,
            overlay=b"", inside=b"", timestamp=0x3BF0A000, bad_import_rva=False, bound=(), delay_old=False):
    """imports/delay: [(dll, [name or ordinal int])]; exports: [name]; inside: bytes placed
    in the section after everything else (a WinZip self-extractor keeps its zip there);
    bound: DLLs of `imports` written as an old linker's bound import: no lookup table,
    addresses in the IAT; delay_old: the delay-import table in the old (VC6) form, every
    pointer an address (image base 0x10000000)."""
    s = Sect()
    for t in ascii:
        s.put(t.encode("latin-1") + b"\0", 1)
    for t in wide:
        s.put(t.encode("utf-16-le") + b"\0\0", 2)
    ptr = 8 if pe64 else 4
    top = 1 << (ptr * 8 - 1)

    def thunk_table(names, base=0):
        ents = []
        for n in names:
            if isinstance(n, int):
                ents.append(top | n)
            else:
                ents.append(base + s.put(struct.pack("<H", 0) + n.encode() + b"\0", 2))
        fmt = "<Q" if pe64 else "<I"
        return b"".join(struct.pack(fmt, e) for e in ents) + b"\0" * ptr

    dirs = [(0, 0)] * 16
    if imports:
        descs = []
        for d, names in imports:
            nrva = s.put(d.encode() + b"\0", 1)
            if d in bound:
                int_rva = 0
                iat_rva = s.put(b"".join(struct.pack("<I", 0x77E80000 + 16 * i) for i in range(len(names)))
                                + b"\0" * 4)
            else:
                int_rva = s.put(thunk_table(names), ptr)
                iat_rva = s.put(thunk_table(names), ptr)
            descs.append(struct.pack("<IIIII", int_rva, 0, 0, nrva, iat_rva))
        r = s.put(b"".join(descs) + b"\0" * 20)
        dirs[1] = (0x7FFF0000 if bad_import_rva else r, 20 * (len(descs) + 1))
    if delay:
        descs = []
        for d, names in delay:
            va = 0x10000000 if delay_old else 0
            nrva = va + s.put(d.encode() + b"\0", 1)
            int_rva = va + s.put(thunk_table(names, va), ptr)
            iat_rva = va + s.put(b"\0" * (ptr * (len(names) + 1)), ptr)
            hmod = va + s.put(b"\0" * ptr, ptr)
            descs.append(struct.pack("<8I", 0 if delay_old else 1, nrva, hmod, iat_rva, int_rva, 0, 0, 0))
        r = s.put(b"".join(descs) + b"\0" * 32)
        dirs[13] = (r, 32 * (len(descs) + 1))
    if exports:
        code = s.put(b"\xc3" * 16)
        name_rvas = [s.put(n.encode() + b"\0", 1) for n in sorted(exports)]
        afunc = s.put(b"".join(struct.pack("<I", code) for _ in exports))
        anames = s.put(b"".join(struct.pack("<I", r) for r in name_rvas))
        aords = s.put(b"".join(struct.pack("<H", i) for i in range(len(exports))))
        dllname = s.put(b"fixture.dll\0", 1)
        r = s.put(struct.pack("<IIHHIIIIIII", 0, 0, 0, 0, dllname, 1, len(exports), len(exports),
                              afunc, anames, aords))
        dirs[0] = (r, 40)
    if version is not None:
        blob = version_blob(version)
        # root (type 16) -> name 1 -> language 0x409 -> data entry
        base = s.rva() + (-len(s.b) % 4)
        root = struct.pack("<IIHHHH", 0, 0, 0, 0, 0, 1) + struct.pack("<II", 16, 0x80000000 | 0x18)
        name = struct.pack("<IIHHHH", 0, 0, 0, 0, 0, 1) + struct.pack("<II", 1, 0x80000000 | 0x30)
        lang = struct.pack("<IIHHHH", 0, 0, 0, 0, 0, 1) + struct.pack("<II", 0x409, 0x48)
        data_rva = base + 0x58
        entry = struct.pack("<IIII", data_rva, len(blob), 1252, 0)
        r = s.put(root + name + lang + entry + blob)
        assert r == base
        dirs[2] = (base, 0x58 + len(blob))
    if inside:
        s.put(inside, 1)
    raw = bytes(pad(bytes(s.b), 0x200))
    vsize = len(s.b)
    # headers
    opt_size = 240 if pe64 else 224
    h = bytearray(0x400)
    h[0:2] = b"MZ"
    struct.pack_into("<I", h, 0x3C, 0x40)
    h[0x40:0x44] = b"PE\0\0"
    chars = 0x0102 | (0x2000 if dll else 0)
    struct.pack_into("<HHIIIHH", h, 0x44, 0x8664 if pe64 else 0x14C, 1, timestamp, 0, 0, opt_size, chars)
    o = 0x58
    struct.pack_into("<H", h, o, 0x20B if pe64 else 0x10B)
    if pe64:
        struct.pack_into("<Q", h, o + 24, 0x180000000)
    else:
        struct.pack_into("<I", h, o + 28, 0x10000000)
    struct.pack_into("<IIHHHHHHI", h, o + 32, 0x1000, 0x200, 4, 0, 0, 0, 4, 0, 0)
    struct.pack_into("<II", h, o + 56, 0x1000 + ((vsize + 0xFFF) & ~0xFFF), 0x400)
    struct.pack_into("<H", h, o + 68, 2)
    dd = o + (112 if pe64 else 96)
    struct.pack_into("<I", h, dd - 4, 16)
    for i, (rva, size) in enumerate(dirs):
        struct.pack_into("<II", h, dd + 8 * i, rva, size)
    sh = o + opt_size
    h[sh:sh + 8] = b".data\0\0\0"
    struct.pack_into("<IIIIIIHHI", h, sh + 8, vsize, 0x1000, len(raw), 0x400, 0, 0, 0, 0, 0xC0000040)
    return bytes(h) + raw + overlay


def zip_bytes(members, method=zipfile.ZIP_DEFLATED):
    bio = io.BytesIO()
    with zipfile.ZipFile(bio, "w", method) as z:
        for name, data in members:
            z.writestr(name, data)
    return bio.getvalue()


# ------------------------------------------------------------------ fixtures

FIX_ASCII = [
    "glVertex3f", "wglGetProcAddress", "glActiveTextureARB", "glTexImage3DEXT", "glDrawRangeElements",
    "wglSwapIntervalEXT", "gluLookAt", "GL_ARB_multitexture", "...using GL_EXT_texture_env_add",
    "GL_NV_fog_distance GL_EXT_bgra", "GL_TEXTURE0_ARB", "GL_TEXTURE_2D", "GL_FOO_bar", "qglBegin",
    "_glEnd@0", "glConfig", "opengl32", "OpenGLDrv.OpenGLRenderDevice", "GLW_StartOpenGL", "glide2x.dll",
    "d3d8.dll", "sgl.dll", "SysLogLib.dll", "3dfxvgl", "r_glDriver", "gl_ext_swapinterval", "riva tnt",
    "Initializing OpenGL subsystem", "GL_EXT_bgra not supported - bailing out.", "EXT_point_parameters",
    "?glBegin@UOpenGLRenderDevice@@2P6GXI@ZA",
]
FIX_WIDE = ["GL_EXT_texture_env_combine", "glTexEnvi", "3dfxvgl.dll", "_GL_EXT_secondary_color", "UseS3TC"]
FIX_IMPORTS = [("opengl32.dll", ["glBegin", "glEnd", 12]), ("gdi32.dll", ["ChoosePixelFormat", "SwapBuffers"]),
               ("kernel32.dll", ["LoadLibraryA", "GetProcAddress"])]
FIX_DELAY = [("glu32.dll", ["gluPerspective"])]
IMPL_EXPORTS = ["glBegin", "glEnd", "glVertex3f", "glColor4f", "glClear", "glFlush", "glFinish", "glEnable",
                "glDisable", "glViewport", "wglCreateContext"]


def fixture():
    return make_pe(FIX_ASCII, FIX_WIDE, FIX_IMPORTS, FIX_DELAY,
                   version={"CompanyName": "nvlegacy", "ProductName": "Fixture", "FileVersion": "1.2.3.4"})


def keys(d):
    return set(d)


def check_fixture(fs, what):
    expect_eq(fs.error, None, f"{what}: no parse error")
    expect_eq(fs.kind, "PE32 DLL", f"{what}: kind")
    expect_eq(fs.linked, "2001-11-13", f"{what}: link date")
    expect_eq(fs.version.get("ProductName"), "Fixture", f"{what}: ProductName")
    expect_eq(fs.version.get("FileVersion"), "1.2.3.4", f"{what}: FileVersion string")
    expect_eq(fs.version.get("FileVersion#"), "1.2.3.4", f"{what}: fixed file version")
    expect_eq(set(fs.gl_imports()), {("opengl32.dll", "glBegin"), ("opengl32.dll", "glEnd"),
                                     ("opengl32.dll", "#12"), ("glu32.dll", "gluPerspective")},
              f"{what}: OpenGL imports (gdi32, kernel32 left out; delay import in)")
    want_funcs = {"glVertex3f": "GL 1.1", "glBegin": "GL 1.1", "glEnd": "GL 1.1", "glTexEnvi": "GL 1.1",
                  "glActiveTextureARB": "extension function", "glTexImage3DEXT": "extension function",
                  "glDrawRangeElements": "GL 1.2-1.5", "wglGetProcAddress": "WGL",
                  "wglSwapIntervalEXT": "WGL extension", "gluLookAt": "GLU", "gluPerspective": "GLU"}
    expect_eq({n: c for n, (c, _) in fs.funcs.items()}, want_funcs, f"{what}: entry points and classes")
    expect_eq(fs.funcs["glTexEnvi"][1], {"utf16"}, f"{what}: glTexEnvi found as UTF-16LE")
    expect_eq(keys(fs.cats["rejected"]), {"glConfig", "GL_FOO_bar"},
              f"{what}: not counted (qglBegin, _glEnd@0, GL_TEXTURE0_ARB, GL_TEXTURE_2D are no candidates)")
    expect_eq(keys(fs.cats["ext"]), {"GL_ARB_multitexture", "GL_EXT_texture_env_add", "GL_NV_fog_distance",
                                     "GL_EXT_bgra", "GL_EXT_texture_env_combine", "GL_EXT_secondary_color"},
              f"{what}: extensions (one after an underscore, two UTF-16LE)")
    expect_eq(fs.cats["ext"]["GL_EXT_texture_env_combine"], {"utf16"}, f"{what}: UTF-16LE extension")
    expect_eq(keys(fs.cats["ext_bare"]), {"EXT_point_parameters"}, f"{what}: bare extension")
    expect_eq(keys(fs.cats["module"]), {"opengl32", "OpenGLDrv.OpenGLRenderDevice", "3dfxvgl", "3dfxvgl.dll",
                                        "opengl32.dll", "glu32.dll"},
              f"{what}: OpenGL modules (not GLW_StartOpenGL, SysLogLib.dll, sgl.dll, glide2x.dll, gdi32.dll)")
    expect_eq(fs.api3d(), {"glide2x.dll", "d3d8.dll", "sgl.dll"}, f"{what}: other 3D APIs")
    expect_eq(keys(fs.cats["pf"]), {"ChoosePixelFormat", "SwapBuffers", "ChoosePixelFormat (imported from gdi32.dll)",
                                    "SwapBuffers (imported from gdi32.dll)"}, f"{what}: pixel-format functions")
    expect_eq(keys(fs.cats["cvar"]), {"r_glDriver", "gl_ext_swapinterval", "UseS3TC"}, f"{what}: GL settings")
    expect_eq(keys(fs.cats["vendor"]), {"riva tnt"}, f"{what}: vendor strings")
    expect_eq(keys(fs.cats["text"]), {"Initializing OpenGL subsystem"},
              f"{what}: GL text (no identifiers, no decorated names)")
    expect_eq(keys(fs.cats["req"]), {"GL_EXT_bgra not supported - bailing out."}, f"{what}: requirement messages")
    expect_eq(fs.role(), "imports OpenGL", f"{what}: role")


def cross_check_imports(path, what):
    """check_imports.py's parser (tools/gen) and glstrings' must list the same imports."""
    ours = sorted(glstrings.PE(Path(path).read_bytes()).imports())
    theirs = sorted(check_imports.PE(path).imports())
    expect_eq(ours, theirs, f"{what}: imports equal to check_imports.py's")


def main():
    if OUT.exists():
        shutil.rmtree(OUT)
    game = OUT / "game"
    (game / "System").mkdir(parents=True)

    # 1. the fixture, in memory and on disk
    fix = fixture()
    check_fixture(glstrings.scan_pe_bytes("fix.dll", fix, NAMES), "fixture")
    (game / "System" / "fix.dll").write_bytes(fix)
    cross_check_imports(game / "System" / "fix.dll", "fixture")

    # 2. PE32+ with an ordinal import
    pe64 = make_pe(["glFlush"], imports=[("OPENGL32.dll", [5, "glFlush"])], dll=False, pe64=True)
    fs = glstrings.scan_pe_bytes("x64.exe", pe64, NAMES)
    expect_eq(fs.kind, "PE32+ EXE", "PE32+: kind")
    expect_eq(set(fs.gl_imports()), {("OPENGL32.dll", "#5"), ("OPENGL32.dll", "glFlush")}, "PE32+: imports")
    (game / "x64.exe").write_bytes(pe64)      # (check_imports.py reads PE32 thunks only: no cross-check)

    # 3. an OpenGL implementation (exports gl* and an ICD entry)
    impl = make_pe(["GL_ARB_impl_only"], exports=IMPL_EXPORTS + ["DrvSetContext"])
    fs = glstrings.scan_pe_bytes("gl/impl.dll", impl, NAMES)
    expect_eq(fs.role(), "OpenGL implementation", "implementation: role")
    expect_eq(set(fs.gl_exports()), set(IMPL_EXPORTS) | {"DrvSetContext"}, "implementation: GL exports")
    (game / "gl").mkdir()
    (game / "gl" / "impl.dll").write_bytes(impl)

    # 4. malformed files: cut short, and a bad import directory
    fs = glstrings.scan_pe_bytes("short.dll", fix[:0x300], NAMES)
    expect(fs.error is not None and fs.role() is None, f"truncated: error reported, nothing found ({fs.error})")
    bad = make_pe(["GL_ARB_multitexture", "glBegin", "glEnd", "glFlush", "glClear", "glFinish"],
                  imports=FIX_IMPORTS, bad_import_rva=True)
    fs = glstrings.scan_pe_bytes("bad.dll", bad, NAMES)
    expect(fs.error is not None and fs.error.startswith("imports:"), f"bad import RVA: error ({fs.error})")
    expect_eq(keys(fs.cats["ext"]), {"GL_ARB_multitexture"}, "bad import RVA: strings still scanned")
    expect_eq(fs.role(), "binds OpenGL by name", "bad import RVA: role from the strings")
    (game / "bad.dll").write_bytes(bad)
    oldd = make_pe(["glBegin"], delay=[("OPENGL32.dll", ["glBegin", "glEnd", 7])], delay_old=True)
    expect_eq(glstrings.PE(oldd).imports(), [("OPENGL32.dll", "glBegin"), ("OPENGL32.dll", "glEnd"),
                                             ("OPENGL32.dll", "#7")], "old-style delay import (addresses)")
    longname = "?" + "Aa@" * 400      # C++ decorated names run past 512 characters
    expect_eq(glstrings.PE(make_pe(imports=[("MFC.dll", [longname])])).imports(), [("MFC.dll", longname)],
              "an import name of 1201 characters")
    old = make_pe(["glBegin"], imports=[("KERNEL32.dll", ["LoadLibraryA"]), ("OPENGL32.dll", ["glBegin"])],
                  bound=("KERNEL32.dll",))
    fs = glstrings.scan_pe_bytes("old.dll", old, NAMES)
    expect_eq(fs.error, None, "bound import without names: no error")
    expect_eq(fs.imports, [("KERNEL32.dll", "(bound)"), ("OPENGL32.dll", "glBegin")],
              "bound import without names: the DLL kept, the next descriptor read")

    # 5. the overlay
    ov = make_pe(["glBegin"], overlay=b"\0GL_ARB_overlay_only\0")
    expect("GL_ARB_overlay_only" not in glstrings.scan_pe_bytes("o", ov, NAMES).cats["ext"], "overlay skipped")
    expect("GL_ARB_overlay_only" in glstrings.scan_pe_bytes("o", ov, NAMES, overlay=True).cats["ext"],
           "overlay read with --overlay")

    # 6. zips: after the image (an archive in the overlay) and inside it (a WinZip
    #    self-extractor's section); members stored, so their bytes are in the container
    members = [("System/inner.dll", fix),
               ("System/Game.ini", b"[Engine.Engine]\r\nRenderDevice=OpenGLDrv.OpenGLRenderDevice\r\n"
                                   b"[OpenGLDrv.OpenGLRenderDevice]\r\nUseS3TC=1\r\n[Other]\r\nX=1\r\n"),
               ("Main/game.cfg", b'seta r_glDriver "opengl32"\nseta name "player"\n'),
               ("readme.txt", b"GL_ARB_zipped_only\n")]
    sfx_in = make_pe(["glBegin"], inside=zip_bytes(members, zipfile.ZIP_STORED))
    fs = glstrings.scan_pe_bytes("sfx.exe", sfx_in, NAMES)
    expect(fs.zipped > 0, "zip inside the image: found")
    expect("GL_ARB_zipped_only" not in fs.cats["ext"] and "GL_ARB_multitexture" not in fs.cats["ext"],
           "zip inside the image: members' bytes not the container's strings")
    (game / "sfx.exe").write_bytes(sfx_in)
    (OUT / "pk").mkdir()
    (OUT / "pk" / "pak0.pk3").write_bytes(zip_bytes(members))
    sfx_after = make_pe(["glBegin"], overlay=zip_bytes(members))
    (OUT / "pk" / "setup.exe").write_bytes(sfx_after)

    # 7. a directory walk: non-PE files and symbolic links are skipped
    (game / "System" / "notpe.dll").write_bytes(b"MZ" + b"\0" * 100)
    (game / "System" / "readme.txt").write_bytes(b"glBegin GL_ARB_multitexture\n")
    (game / "System" / "Game.ini").write_bytes(members[1][1])
    try:
        os.symlink("fix.dll", game / "System" / "link.dll")
    except OSError:
        pass
    opts = {"archives": True, "overlay": False, "config": True}
    rep = glstrings.scan_path(game, NAMES, opts)
    expect_eq([f.name for f in rep.files], ["bad.dll", "gl/impl.dll", "sfx.exe", "sfx.exe!System/inner.dll",
                                            "System/fix.dll", "x64.exe"],
              "walk: PE files in order, archive members, no symlink, no fake PE")
    expect_eq([n for n, _ in rep.configs], ["sfx.exe!Main/game.cfg", "sfx.exe!System/Game.ini",
                                             "System/Game.ini"], "walk: configuration files, in order")
    cfg = dict(rep.configs)
    expect_eq(cfg["System/Game.ini"], ["[Engine.Engine] RenderDevice=OpenGLDrv.OpenGLRenderDevice",
                                       "[OpenGLDrv.OpenGLRenderDevice] UseS3TC=1"], "ini: GL section and line")
    expect_eq(cfg["sfx.exe!Main/game.cfg"], ['seta r_glDriver "opengl32"'], "cfg: GL settings only")
    glini = glstrings.scan_config("System/OpenGlDrv.ini",
                                  "[Default]\nUseS3TC=1\n[NVIDIA Corporation/RIVA TNT (AGP)]\nUseZTrick=0\n")
    expect_eq(glini, ["[Default]", "[Default] UseS3TC=1", "[NVIDIA Corporation/RIVA TNT (AGP)]"],
              "OpenGL-named ini: sections and the first section's keys")
    rep = glstrings.scan_path(OUT / "pk", NAMES, opts)
    expect_eq([f.name for f in rep.files], ["pak0.pk3!System/inner.dll", "setup.exe",
                                            "setup.exe!System/inner.dll"], "pk3 and zip in the overlay")
    expect(all(f.overlay == 0 for f in rep.files[:1]) and rep.files[1].overlay > 0, "setup.exe: overlay noted")
    check_fixture(rep.files[0], "pk3 member")
    with contextlib.redirect_stdout(io.StringIO()):
        expect_eq(glstrings.main([str(OUT / "pk")]), 0, "per-file mode without --archives runs")

    # 8. the command line: Markdown, JSON, baseline
    tool = [sys.executable, "-I", str(HERE.parent / "glstrings.py")]
    (OUT / "base.txt").write_text("# covered\nglBegin glEnd\nGL_ARB_multitexture\n")
    r = subprocess.run(tool + ["--aggregate", "--archives", "--title", "Fixture game", "--baseline",
                               str(OUT / "base.txt"), str(game)], capture_output=True, text=True)
    expect_eq(r.returncode, 0, f"cli aggregate: exit code ({r.stderr.strip()})")
    md = r.stdout
    for want in ("## Fixture game", "| `System/fix.dll` |", "| `gl/impl.dll` |",
                 "`gl/impl.dll` is an OpenGL implementation (10 gl* exports, 1 ICD Drv* exports",
                 "**OpenGL imports from opengl32.dll** (5)",
                 "- `sfx.exe!System/inner.dll`, `System/fix.dll` (3): `#12`, `glBegin`, `glEnd`",
                 "- `x64.exe` (2): `#5`, `glFlush`",
                 "- `sfx.exe!System/inner.dll`, `System/fix.dll` (2): `glActiveTextureARB`, `glTexImage3DEXT`",
                 "- `bad.dll`, `sfx.exe`, `sfx.exe!System/inner.dll`, `System/fix.dll` (1): `glBegin`",
                 "`EXT_point_parameters`", "`[OpenGLDrv.OpenGLRenderDevice] UseS3TC=1`",
                 "\"GL_EXT_bgra not supported - bailing out.\""):
        expect(want in md, f"cli aggregate: line with {want!r}")
    expect("GL_ARB_impl_only" not in md.split("**GL 1.1 entry points named**")[1].split("**OpenGL modules")[0],
           "cli aggregate: the implementation's strings are left out of the client lists")
    beyond = [ln for ln in md.splitlines() if ln.startswith("- **Not in the baseline**")]
    expect(len(beyond) == 1 and "`glVertex3f`" in beyond[0] and "`glBegin`" not in beyond[0]
           and "`GL_ARB_multitexture`" not in beyond[0], f"cli baseline: {beyond}")
    r = subprocess.run(tool + ["--json", "--aggregate", str(game)], capture_output=True, text=True)
    expect_eq(r.returncode, 0, "cli json: exit code")
    js = json.loads(r.stdout)
    agg = js[0]["aggregate"]
    expect_eq(agg["functions"]["GL 1.1"]["glTexEnvi"], ["System/fix.dll"], "cli json: aggregate entry point")
    expect_eq(agg["imports"]["opengl32.dll #12"], ["System/fix.dll"], "cli json: ordinal import")
    r = subprocess.run(tool + [str(game / "System" / "fix.dll")], capture_output=True, text=True)
    expect(r.returncode == 0 and r.stdout.startswith("### `fix.dll`")
           and "role: imports OpenGL." in r.stdout and "version: nvlegacy Fixture 1.2.3.4" in r.stdout,
           "cli per file: heading, role, version")
    r = subprocess.run(tool + [str(OUT / "missing")], capture_output=True, text=True)
    expect(r.returncode != 0, "cli: a missing path fails")

    # 9. a DLL linked by MinGW
    cc = shutil.which("i686-w64-mingw32-gcc")
    if not cc:
        print("test_glstrings: SKIP the MinGW DLL (i686-w64-mingw32-gcc not found)")
    else:
        src = OUT / "mingw.c"
        src.write_text('#include <windows.h>\n#include <GL/gl.h>\n'
                       'static const char ext[] = "GL_EXT_compiled_vertex_array";\n'
                       'static const wchar_t wname[] = L"glLockArraysEXT";\n'
                       '__declspec(dllexport) const void *probe(int i)\n'
                       '{ glBegin(GL_TRIANGLES); glEnd(); return i ? (const void *)ext : (const void *)wname; }\n')
        dll = OUT / "mingw.dll"
        r = subprocess.run([cc, "-O1", "-shared", "-o", str(dll), str(src), "-lopengl32"],
                           capture_output=True, text=True)
        expect_eq(r.returncode, 0, f"MinGW DLL builds ({r.stderr.strip()[:200]})")
        if r.returncode == 0:
            fs = glstrings.scan_pe_bytes("mingw.dll", dll.read_bytes(), NAMES)
            expect_eq({n for d, n in fs.gl_imports()}, {"glBegin", "glEnd"}, "MinGW: OpenGL imports")
            expect("GL_EXT_compiled_vertex_array" in fs.cats["ext"], "MinGW: ASCII extension")
            expect(fs.funcs.get("glLockArraysEXT", (None, set()))[1] == {"utf16"}, "MinGW: UTF-16LE entry point")
            expect_eq(fs.role(), "imports OpenGL", "MinGW: role")
            cross_check_imports(dll, "MinGW")

    if failed:
        print(f"test_glstrings: {failed} of {checks} checks failed")
        return 1
    print(f"test_glstrings: {checks} checks ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
