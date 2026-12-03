#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Self-tests for the toolchain checkers in tools/gen (no Watcom or MinGW needed;
the PE part runs only when i686-w64-mingw32-gcc is installed).

Each check_portable rule gets one snippet that must trip it and one close
variant that must not; abi_layout's parser must reject non-fixed-width
members and its OMF/ELF extraction must round-trip; check_imports must
see a denylisted import and a TLS directory; check_ne must pass a clean
synthetic NE module and report each defect planted in a copy of it.
"""
import contextlib
import io
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

GEN = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True   # no __pycache__ in the source tree
sys.path.insert(0, str(GEN))
import abi_layout       # noqa: E402
import check_portable   # noqa: E402
import check_imports    # noqa: E402
import check_ne         # noqa: E402
import w9xfix           # noqa: E402

failed = 0


def expect(cond, what):
    global failed
    if not cond:
        failed += 1
        print(f"FAIL {what}")


def quiet_check(args):
    with contextlib.redirect_stdout(io.StringIO()):
        return check_imports.check(args)


def vs_block(key, value=b"", kids=b"", vlen=None):
    """A Win16 VERSIONINFO block: wLength, wValueLength, the key, the value
    and the children, each 4-byte aligned from the block's start; `vlen`
    other than len(value) makes wrc's defect (the length counts a NUL the
    data lacks)."""
    import struct
    vl = len(value) if vlen is None else vlen
    body = key + b"\0"
    body += bytes(-(4 + len(body)) % 4) + value
    size = 4 + len(body) + (vl - len(value))
    if kids:
        body += bytes(-(4 + len(body)) % 4) + kids
        size = 4 + len(body)
    blk = struct.pack("<HH", size, vl) + body
    return blk + bytes(-len(blk) % 4)


def version_resource(bad=False):
    """A VERSIONINFO of two strings; bad: the first one's NUL missing as wrc
    leaves a string of an even length."""
    strs = (vs_block(b"OriginalFilename", b"nv50.drv", vlen=9) if bad else vs_block(b"OriginalFilename", b"nv50.drv\0")) \
        + vs_block(b"ProductVersion", b"0.9.0\0")
    sfi = vs_block(b"StringFileInfo", kids=vs_block(b"040904E4", kids=strs))
    vfi = vs_block(b"VarFileInfo", kids=vs_block(b"Translation", b"\x09\x04\xe4\x04"))
    return vs_block(b"VS_VERSION_INFO", bytes(52), sfi + vfi)


def make_ne(fixups=((2, 0, 2, 2, 0),), chain=0xFFFF, entry_seg=1, expver=0x400, version=None, **_):
    """A two-segment NE module importing KERNEL: segment 1 (16 bytes of code,
    its fixups, the word at offset 2 = `chain`), segment 2 (16 bytes of data),
    one movable entry point into `entry_seg`; with `version` (bytes) a
    resource table with that RT_VERSION resource after the segments."""
    import struct
    mods = [b"KERNEL"]
    segtab, modtab = 0x40, 0x40 + 16
    imp = b"\x00" + b"".join(bytes([len(m)]) + m for m in mods)
    imptab = modtab + 2 * len(mods)
    ent = bytes([1, 0xFF, 0x01, 0xCD, 0x3F, entry_seg, 0, 0, 0])   # one movable entry, then end
    enttab = imptab + len(imp)
    code = bytearray(16)
    struct.pack_into("<H", code, 2, chain)
    rel = struct.pack("<H", len(fixups)) + b"".join(struct.pack("<BBHHH", *f) for f in fixups)
    pos1 = (0x40 + enttab + len(ent) + 15) & ~15
    pos2 = (pos1 + len(code) + len(rel) + 15) & ~15
    pos3 = pos2 + 16
    rsrctab = enttab
    if version is not None:
        rsrctab = pos3 + len(version) - 0x40
    hdr = b"NE" + struct.pack("<BBHHIHHHHIIHHHHHHHHIHHHBBHHHH", 5, 10, enttab, len(ent), 0, 0x8301, 2, 0x400, 0,
                              0x00010000, 0, 2, len(mods), 0, segtab, rsrctab, enttab, modtab, imptab, 0, 1, 4,
                              0, 2, 8, 0, 0, 0, expver)
    segs = struct.pack("<HHHH", pos1 >> 4, 16, 0x0170, 16) + struct.pack("<HHHH", pos2 >> 4, 16, 0x0071, 16)
    mz = bytearray(0x40)
    mz[:2] = b"MZ"
    struct.pack_into("<I", mz, 0x3C, 0x40)
    out = bytearray(mz + hdr + segs + struct.pack("<H", 1) + imp + ent)
    out += bytes(pos1 - len(out)) + code + rel
    out += bytes(pos2 - len(out)) + bytes(16)
    if version is not None:     # alignment shift 2; type 0x8010 id 0x8001; then the end of the table
        out += version + struct.pack("<HHHI", 2, 0x8010, 1, 0) \
            + struct.pack("<HHHHI", pos3 >> 2, (len(version) + 3) >> 2, 0x30, 0x8001, 0) + struct.pack("<H", 0)
    return bytes(out)


def portable_findings(tmp, rel, code):
    p = tmp / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(code)
    try:
        return check_portable.scan(p, rel.split("/")[0])
    finally:
        p.unlink()


# (rule name, file, must trip, must not trip)
CASES = [
    ("compound literal", "shader/a.c",
     "void f(void) { struct s v; v = (struct s){ 1, 2 }; }",
     "void f(void) { if (x) { y(); } g((u32)(a)); }"),
    ("non-constant aggregate initialiser", "core/a.c",
     "void f(int x) {\n    struct s v = { x, 1 };\n}",
     "void f(int x) {\n    struct s v = { 0 };\n    u32 a[2] = { NV_TRUE, 0x10u };\n}"),
    ("variable-length array", "core/a.c",
     "void f(u32 n) {\n    u32 buf[n];\n}",
     "void f(u32 n) {\n    u32 buf[NV50_MAX_CHANNELS];\n    u8 t[sizeof x];\n}"),
    ("_Static_assert", "shader/a.c",
     "_Static_assert(sizeof(int) == 4, \"x\");",
     "typedef char chk[(sizeof(int) == 4) ? 1 : -1];"),
    ("<stdint.h>", "core/a.h", "#include <stdint.h>\n", "#include \"nv50core/types.h\"\n"),
    ("size_t", "pushbuf/a.c", "size_t n;", "u32 n; /* size_t in a comment is fine */"),
    ("compiler builtin", "shader/a.c", "int f(int a) { return __builtin_expect(a, 1); }",
     "int f(int a) { return a; }"),
    ("alloca", "shader/a.c", "void f(int n) { char *p = alloca(n); }", "void f(int n) { char p[16]; }"),
    ("host macro", "core/a.c", "#ifdef _WIN32\n#endif\n", "#ifdef __WATCOMC__\n#endif\n"),
    ("C library call in core", "core/a.c", "void f(void *p) { memset(p, 0, 4); }",
     "void f(void *p) { os_memset(p, 0, 4); vram_free(h, 0); }"),
    ("C library header in core", "core/a.c", "#include <string.h>\n", "#include \"os/os.h\"\n"),
    ("floating point in core", "core/a.c", "float f;", "u32 f; /* no float here */ const char *s = \"double\";"),
    ("C99 declaration in shared header", "pushbuf/a.h",
     "static __inline void f(void) { for (u32 i = 0; i < 4; i++) g(i); }",
     "static __inline void f(void) { u32 i; for (i = 0; i < 4; i++) g(i); }"),
    ("restrict in shared header", "core/include/a.h", "void f(u32 *restrict p);", "void f(u32 *p);"),
]

with tempfile.TemporaryDirectory() as td:
    tmp = Path(td)
    for rule, rel, bad, good in CASES:
        hit = [f for f in portable_findings(tmp, rel, bad) if f": {rule}:" in f]
        miss = [f for f in portable_findings(tmp, rel, good) if f": {rule}:" in f]
        expect(hit, f"check_portable rule '{rule}' did not fire on: {bad!r}")
        expect(not miss, f"check_portable rule '{rule}' fired on the good variant: {miss}")
    # Non-constant initialiser rule: constant forms Open Watcom accepts (probe
    # constant_aggregate_forms) must stay quiet; a local or parameter must trip it.
    nci = "non-constant aggregate initialiser"
    for good in ("    struct nv50_reg_in r = { .offset = 4, .value = 0 };",
                 "    u32 a[2] = { (u32)1, 0 };",
                 "    u32 a[2] = { sizeof(struct pb), 0 };",
                 "    struct s *p[1] = { &g_s };",
                 "    u32 a[2] = { [1] = NV50_SUBCH_3D, [0] = (unsigned long)sizeof g_s };"):
        hits = [f for f in portable_findings(tmp, "core/c.c", "void f(u32 x) {\n" + good + "\n}") if nci in f]
        expect(not hits, f"constant initialiser flagged: {good!r}")
    for bad in ("    u32 a[2] = { x, 0 };",
                "    struct nv50_reg_in r = { .offset = x, .value = 0 };",
                "    u32 a[2] = { (u32)x, 0 };",
                "    u32 a[1] = { f(1) };"):
        hits = [f for f in portable_findings(tmp, "core/c.c", "void g(u32 x) {\n" + bad + "\n}") if nci in f]
        expect(hits, f"non-constant initialiser not flagged: {bad!r}")
    # size_t is allowed in shader/ headers (HAL-only), not in core/ or pushbuf/ headers.
    expect(not portable_findings(tmp, "shader/include/x.h", "size_t n;"), "size_t flagged in shader/include")
    expect(portable_findings(tmp, "core/include/x.h", "size_t n;"), "size_t not flagged in core/include")

    # Directory scoping: the core-only rules stay quiet in shader/.
    expect(not portable_findings(tmp, "shader/b.c", "#include <stdlib.h>\nvoid f(void *p) { free(p); }"),
           "core-only libc rule fired in shader/")

    # abi_layout: parser strictness.
    for bad in ("struct a { enum nv50_status s; };", "struct a { int x; };", "struct a { u32 *p; };",
                "struct a { struct b inner; };",
                "union u { u32 a; u64 b; };",                                 # unions rejected
                "struct a { u32 x; } __attribute__((packed));",              # tail after brace
                "typedef struct a { u32 x; } a_t;",
                "struct { u32 x; } anon;",
                "struct a { struct b { u32 y; } in; };"):
        try:
            abi_layout.parse_structs(bad)
            expect(False, f"abi_layout accepted {bad!r}")
        except SystemExit:
            pass
    st = abi_layout.parse_structs("struct a { u32 x, y[2]; gpu_addr g; };\nstruct b { struct a in; u64 z; };")
    expect(st == [("a", [("x", "u32"), ("y", "u32"), ("g", "gpu_addr")]), ("b", [("in", "struct a"), ("z", "u64")])],
           f"abi_layout parse: {st}")

    # abi_layout: generate, compile with the host compiler, extract.
    root = GEN.parents[1]
    api = root / "core/include/nv50core/api.h"
    src = tmp / "abi.c"
    ent = abi_layout.gen(api, src)
    obj = tmp / "abi.o"
    r = subprocess.run(["gcc", "-std=c99", "-DNV50_HOST_LINUX=1", f"-I{root / 'core/include'}", "-c",
                        str(src), "-o", str(obj)], capture_output=True, text=True)
    expect(r.returncode == 0, f"gcc abi.c: {r.stderr}")
    if r.returncode == 0:
        vals = abi_layout.extract(obj)
        expect(len(vals) == len(ent), "abi_layout extract count")
        labels = [l for l, _ in ent]
        probs = abi_layout.alignment_problems(abi_layout.parse_structs(api.read_text()), labels, vals)
        expect(not probs, f"api.h breaks the u64 alignment rule under gcc: {probs}")

    # abi_layout: the alignment rule itself, on a header that breaks it (GCC x86-64
    # aligns u64 to 8 by itself, so the bad offset needs packing to show up).
    bad_h = tmp / "bad.h"
    bad_h.write_text("#pragma pack(push, 4)\n"
                     "struct x1 { u32 a; u64 b; };\n"          # b at 4, sizeof 12
                     "struct x2 { u64 a; u32 b; };\n"          # sizeof 12
                     "struct x3 { u32 a; struct x2 in; };\n"   # in at 4, sizeof 16 is fine
                     "struct x4 { u32 a; u32 b; };\n"          # no u64: sizeof 8, no rule
                     "struct x5 { u32 a; };\n"                 # no u64: sizeof 4 is allowed
                     "#pragma pack(pop)\n")
    src2 = tmp / "bad.c"
    ent2 = abi_layout.gen(bad_h, src2)
    obj2 = tmp / "bad.o"
    hdr = tmp / "inc/nv50core"
    hdr.mkdir(parents=True)
    (hdr / "api.h").write_text('#include "nv50core/types.h"\n' + bad_h.read_text())
    (hdr / "types.h").write_text((root / "core/include/nv50core/types.h").read_text())
    r = subprocess.run(["gcc", "-std=c99", "-DNV50_HOST_LINUX=1", f"-I{tmp / 'inc'}", "-c", str(src2),
                        "-o", str(obj2)], capture_output=True, text=True)
    expect(r.returncode == 0, f"gcc bad.c: {r.stderr}")
    if r.returncode == 0:
        probs = abi_layout.alignment_problems(abi_layout.parse_structs(bad_h.read_text()),
                                              [l for l, _ in ent2], abi_layout.extract(obj2))
        joined = " | ".join(probs)
        expect(len(probs) == 4 and "x1.b" in joined and "struct x1 " in joined
               and "struct x2" in joined and "x3.in" in joined,
               f"alignment rule findings: {probs}")

    # check_imports on a real MinGW DLL, when the cross compiler exists.
    if shutil.which("i686-w64-mingw32-gcc"):
        c = tmp / "t.c"
        c.write_text("#include <windows.h>\n"
                     "__declspec(dllexport) DWORD __stdcall T(void) { return GetTickCount(); }\n")
        dll = tmp / "t.dll"
        r = subprocess.run(["i686-w64-mingw32-gcc", "-O2", "-shared", "-static-libgcc", str(c), "-o", str(dll)],
                           capture_output=True, text=True)
        expect(r.returncode == 0, f"mingw t.dll: {r.stderr}")
        if r.returncode == 0:
            pe = check_imports.PE(dll)
            imps = pe.imports()
            expect(("KERNEL32.dll", "GetTickCount") in imps, f"imports: {imps}")
            expect(pe.tls() is not None, "default MinGW DLL startup should carry a TLS directory")
            deny = tmp / "deny.txt"
            deny.write_text("KERNEL32.dll GetTickCount  # test\n")
            expect(quiet_check([str(dll), "--deny", str(deny), "--allow-tls"]) == 1,
                   "denylisted import not reported")
            exp = tmp / "exp"
            exp.mkdir()
            names = sorted({n for d, n in imps if d.lower() == "kernel32.dll"})
            (exp / "kernel32.txt").write_text("\n".join(names) + "\n")
            (exp / "msvcrt.txt").write_text("\n".join(n for d, n in imps if d.lower() == "msvcrt.dll") + "\n")
            expect(quiet_check([str(dll), "--exports", str(exp), "--allow-tls"]) == 0,
                   "complete export lists rejected")
            (exp / "kernel32.txt").write_text("\n".join(n for n in names if n != "GetTickCount") + "\n")
            expect(quiet_check([str(dll), "--exports", str(exp), "--allow-tls"]) == 1,
                   "import missing from export list not reported")
            expect("T@0" in check_imports.PE(dll).exports(), "exports of t.dll")
    else:
        print("test_gen_tools: MinGW not found, check_imports PE tests skipped")

    # check_ne on synthetic NE modules: one clean, then one defect each.
    def ne_problems(name, **kw):
        p = tmp / f"{name}.drv"
        p.write_bytes(make_ne(**kw))
        return check_ne.NE(p).problems(0x400)

    clean = ne_problems("clean")
    expect(clean == [], f"clean NE module reported: {clean}")
    probs = ne_problems("dangling", fixups=[(2, 0, 2, 3, 0)])           # SEGMENT -> seg 3 of 2
    expect(len(probs) == 1 and "target segment 3 is not in the segment table" in probs[0],
           f"dangling segment fixup: {probs}")
    probs = ne_problems("badmod", fixups=[(3, 1, 2, 2, 5)])             # FAR_ADDR -> module 2 of 1
    expect(len(probs) == 1 and "module index 2" in probs[0], f"module index: {probs}")
    probs = ne_problems("loop", fixups=[(2, 0, 2, 2, 0)], chain=0x0002)
    expect(len(probs) == 1 and "loops" in probs[0], f"looping chain: {probs}")
    probs = ne_problems("leaves", fixups=[(2, 0, 2, 2, 0)], chain=0x0100)
    expect(len(probs) == 1 and "leaves the segment" in probs[0], f"chain off the segment: {probs}")
    probs = ne_problems("additive", fixups=[(2, 4, 2, 2, 0)], chain=0x1234)   # additive: no chain
    expect(probs == [], f"additive fixup followed as a chain: {probs}")
    probs = ne_problems("entry", entry_seg=5)
    expect(len(probs) == 1 and "entry @1: segment 5" in probs[0], f"entry into missing segment: {probs}")
    probs = ne_problems("version", version=version_resource())
    expect(probs == [], f"a sound version resource reported: {probs}")
    probs = ne_problems("badversion", version=version_resource(bad=True))
    expect(len(probs) >= 1 and "OriginalFilename: the value's 9 bytes do not end in its NUL" in probs[0],
           f"wrc's missing NUL: {probs}")
    probs = ne_problems("expver", expver=0x30A)
    expect(len(probs) == 1 and "expected Windows version 3.10" in probs[0], f"expver: {probs}")
    with contextlib.redirect_stdout(io.StringIO()):
        rc_bad = check_ne.check([str(tmp / "dangling.drv")])
        rc_ok = check_ne.check([str(tmp / "clean.drv"), "--min-expver", "4.0"])
    expect(rc_bad == 1 and rc_ok == 0, f"check_ne.check exit codes {rc_bad}, {rc_ok}")

    # w9xfix: LE objects as wlink leaves them (bases 0x10000/0x17000, the data
    # object not executable) must come out executable at base 0; checked
    # byte-for-byte against fixlink -vxd32 on vesamini.vxd (docs/toolchain.md).
    import struct
    le = bytearray(0x40 + 0x100)
    le[:2] = b"MZ"
    struct.pack_into("<I", le, 0x3C, 0x40)
    le[0x40:0x42] = b"LE"
    struct.pack_into("<II", le, 0x40 + 0x40, 0xC4, 2)              # object table at LE+0xC4, 2 objects
    struct.pack_into("<IIIIII", le, 0x40 + 0xC4, 0x6A8A, 0x10000, 0x2045, 1, 7, 0)
    struct.pack_into("<IIIIII", le, 0x40 + 0xC4 + 24, 0x20E8, 0x17000, 0x2043, 8, 3, 0)
    vxd = tmp / "t.vxd"
    vxd.write_bytes(bytes(le))
    with contextlib.redirect_stdout(io.StringIO()):
        rc_before = w9xfix.check_vxd(str(vxd))
        w9xfix.fix_vxd(str(vxd))
        rc_after = w9xfix.check_vxd(str(vxd))
    objs = w9xfix.le_objects(vxd.read_bytes())
    expect(rc_before == 1 and rc_after == 0 and [(o["base"], o["flags"]) for o in objs] == [(0, 0x2045), (0, 0x2047)],
           f"w9xfix vxd: {rc_before} {rc_after} {objs}")
    drv = tmp / "ver.drv"
    drv.write_bytes(make_ne(expver=0x30A))
    with contextlib.redirect_stdout(io.StringIO()):
        w9xfix.set_expver(str(drv), "4.0")
    expect(check_ne.NE(drv).expver == 0x400, "w9xfix expver did not set 4.0")

    # w9xfix shared: a minimal PE with two sections (.text, .data) comes out
    # with IMAGE_SCN_MEM_SHARED on both and nothing else changed.
    pe = bytearray(0x200)
    pe[:2] = b"MZ"
    struct.pack_into("<I", pe, 0x3C, 0x80)
    pe[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HH", pe, 0x84, 0x14C, 2)                      # i386, 2 sections
    struct.pack_into("<H", pe, 0x84 + 16, 0xE0)                       # SizeOfOptionalHeader
    tbl = 0x80 + 24 + 0xE0
    pe[tbl:tbl + 5] = b".text"
    struct.pack_into("<I", pe, tbl + 36, 0x60000020)
    pe[tbl + 40:tbl + 45] = b".data"
    struct.pack_into("<I", pe, tbl + 40 + 36, 0xC0000040)
    dll = tmp / "t.dll"
    dll.write_bytes(bytes(pe))
    with contextlib.redirect_stdout(io.StringIO()):
        rc_before = w9xfix.check_shared(str(dll))
        w9xfix.fix_shared(str(dll))
        rc_after = w9xfix.check_shared(str(dll))
    after = bytes(dll.read_bytes())
    _, secs = w9xfix.pe_sections(after)
    expect(rc_before == 1 and rc_after == 0 and secs == [(".text", 0x70000020), (".data", 0xD0000040)]
           and after[:tbl] == bytes(pe[:tbl]), f"w9xfix shared: {rc_before} {rc_after} {secs}")

if failed:
    print(f"test_gen_tools: {failed} failure(s)")
    sys.exit(1)
print("test_gen_tools: ok")
