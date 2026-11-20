#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
gldispatch.py - the OpenGL 1.1 entry table of the ICD (docs/history/plans/opengl-plan.md
4.1, 4.7; rule 4: the input snapshot and the output are committed).

Input (committed, gl/gen/):
  gl11.in      the 336 entries of GLDISPATCHTABLE in table order, one per line:
               "<index>\\t<Name>\\t<return type>\\t<parameter list>" (Name without
               the gl prefix). Made from ref/mesa/src/gallium/frontends/wgl/gldrv.h
               by `extract`; `check-ref` compares it with that file and with
               ReactOS's opengl32 (ref/reactos/dll/opengl/opengl32/glfuncs.h:
               names, table offsets and the x86 stack bytes of each entry).
  gl_impl.in   the entries gl/ implements itself, one name a line: each
               becomes a wrapper calling gli_<Name>(struct gl_context *, ...)
               with the same parameters.
  glext.in     the extension entries gl/ has beyond the table, one per line:
               "<Name>\\t<return type>\\t<parameter list>\\t<extension>"; each
               is implemented (named in gl_impl.in) or derived from one that is
               (the MultiTexCoord*ARB forms, DrawRangeElementsEXT). gl/caps.c
               hands one out (DrvGetProcAddress) only while it reports the
               entry's extension (rule 1). `check-ref` compares every signature
               with ref/mesa's GL/glext.h.

Output (committed, gl/gen/; `make test` regenerates into build/ and diffs):
  gl_entries.h the entry indices GL_E_<Name>, GL_E_COUNT, a pointer type
               gl_pfn_<Name> per entry, the prototypes of the gli_ functions
  gl_entries.c the 336 entry points: implemented ones call gli_<Name> with the
               current context; the families below are derived from one
               implemented entry (Vertex*, Color*, TexCoord*, Normal*, Rect*,
               the d forms of the matrix calls, PixelStoref; RasterPos*,
               Index*, EvalCoord*, MapGrid*d, PixelTransferi, EdgeFlagv);
               every other entry is a stub
               that sets GL_INVALID_OPERATION and logs its name once
               (gl_stub_hit). Then the table in GLDISPATCHTABLE order and the
               names. After them the extension entries of glext.in
               (GL_X_<Name>, gl_ext_table, gl_ext_names, gl_ext_exts).

Usage:
  gldispatch.py extract GLDRV_H > gl/gen/gl11.in
  gldispatch.py gen IN_DIR OUT_DIR          (gl11.in + gl_impl.in + glext.in -> the two files)
  gldispatch.py check-ref [REPO]            (gl11.in against ref/mesa and ref/reactos,
                                             glext.in against ref/mesa's GL/glext.h,
                                             gl/glapi.h's enums against ref/mesa's GL/gl.h)
"""
import os
import re
import sys

COUNT = 336                      # OPENGL_VERSION_110_ENTRIES (gldrv.h)

SIZE8 = ("GLdouble", "GLclampd")


def norm_param(p):
    """'const GLvoid* *params' -> 'const GLvoid **params'"""
    p = " ".join(p.replace("*", " * ").split())
    toks = p.split(" ")
    if p == "void" or p == "":
        return "void"
    # the name is the last identifier, the stars before it belong to it
    name = toks[-1]
    i = len(toks) - 1
    stars = ""
    while i > 0 and toks[i - 1] == "*":
        stars += "*"
        i -= 1
    typ = " ".join(toks[:i])
    return "%s %s%s" % (typ, stars, name)


def norm_params(s):
    s = s.strip()
    if s in ("", "void"):
        return "void"
    return ", ".join(norm_param(p) for p in s.split(","))


def norm_ret(r):
    """'const GLubyte  *' -> 'const GLubyte *'"""
    return " ".join(r.replace("*", " * ").split()).replace("* *", "**")


def extract(path):
    rx = re.compile(r"^\s*(.+?)\s*\(\s*APIENTRY\s*\*\s*gl(\w+)\s*\)\s*\((.*)\)\s*;")
    out = []
    in_table = False
    with open(path, encoding="latin-1") as f:
        for line in f:
            if "typedef struct _GLDISPATCHTABLE" in line:
                in_table = True
                continue
            if in_table and line.strip().startswith("}"):
                break
            if not in_table:
                continue
            m = rx.match(line)
            if not m:
                continue
            out.append((m.group(2), norm_ret(m.group(1)), norm_params(m.group(3))))
    return out


def read_in(path):
    ents = []
    with open(path) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            idx, name, ret, params = line.rstrip("\n").split("\t")
            if int(idx) != len(ents):
                raise SystemExit("%s: entry %s out of order" % (path, idx))
            ents.append((name, ret, params))
    if len(ents) != COUNT:
        raise SystemExit("%s: %d entries, want %d" % (path, len(ents), COUNT))
    return ents


def read_impl(path):
    names = []
    with open(path) as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if line:
                names.append(line)
    return names


def read_ext(path):
    """glext.in: (name, return type, parameters, extension) in file order; none if absent"""
    ents = []
    if not os.path.exists(path):
        return ents
    with open(path) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            name, ret, params, ext = line.rstrip("\n").split("\t")
            ents.append((name, ret, params, ext))
    return ents


def split_params(params):
    if params == "void":
        return []
    out = []
    for p in params.split(", "):
        m = re.match(r"^(.*?)(\**)(\w+)$", p)
        typ = (m.group(1).strip() + " " + m.group(2)).strip() if m.group(2) else m.group(1).strip()
        out.append((typ, m.group(3)))
    return out


def stack_bytes(params):
    return sum(8 if t in SIZE8 else 4 for t, _ in split_params(params))


def write_in(ents, f):
    f.write("# GLDISPATCHTABLE (OpenGL 1.1, 336 entries) in table order: index, name without the gl\n")
    f.write("# prefix, return type, parameters. Snapshot of ref/mesa/src/gallium/frontends/wgl/gldrv.h\n")
    f.write("# (Mesa b3dc6dc) made by tools/gen/gldispatch.py extract; checked against it and against\n")
    f.write("# ReactOS's opengl32 glfuncs.h by `gldispatch.py check-ref` (make gen-check).\n")
    for i, (n, r, p) in enumerate(ents):
        f.write("%d\t%s\t%s\t%s\n" % (i, n, r, p))


# ------------------------------------------------------------------ derivations

TYPES = {"b": "GLbyte", "s": "GLshort", "i": "GLint", "f": "GLfloat", "d": "GLdouble",
         "ub": "GLubyte", "us": "GLushort", "ui": "GLuint"}
# GL 1.1 table 2.6: signed (2c + 1) / (2^b - 1), unsigned c / (2^b - 1); gl_int.h macros
NORM = {"b": "GL_NB", "s": "GL_NS", "i": "GL_NI", "ub": "GL_NUB", "us": "GL_NUS", "ui": "GL_NUI",
        "f": "(GLfloat)", "d": "(GLfloat)"}


def comps(params, n):
    """the n component expressions of a scalar or v form"""
    ps = split_params(params)
    if len(ps) == 1 and ps[0][0].endswith("*"):
        return ["%s[%d]" % (ps[0][1], k) for k in range(n)]
    return [nm for _, nm in ps]


def derive(name, params, impl):
    """(target, argument list) for an entry derived from an implemented one, or None"""
    m = re.match(r"^Vertex([234])([sifd])(v?)$", name)
    if m and "Vertex4f" in impl and name != "Vertex4f":
        n = int(m.group(1))
        return "Vertex4f", ["(GLfloat)" + x for x in comps(params, n)] + ["0.0f", "0.0f", "0.0f", "1.0f"][n:]
    m = re.match(r"^Color([34])(b|s|i|f|d|ub|us|ui)(v?)$", name)
    if m:
        n, t = int(m.group(1)), m.group(2)
        if t == "ub" and "Color4ub" in impl and name != "Color4ub":
            c = comps(params, n) + (["255"] if n == 3 else [])
            return "Color4ub", c
        if t != "ub" and "Color4f" in impl and name != "Color4f":
            c = ["%s(%s)" % (NORM[t], x) for x in comps(params, n)] + (["1.0f"] if n == 3 else [])
            return "Color4f", c
    m = re.match(r"^TexCoord([1234])([sifd])(v?)$", name)
    if m and "TexCoord4f" in impl and name != "TexCoord4f":
        n = int(m.group(1))
        return "TexCoord4f", ["(GLfloat)" + x for x in comps(params, n)] + ["0.0f", "0.0f", "0.0f", "1.0f"][n:]
    m = re.match(r"^Normal3([bsifd])(v?)$", name)
    if m and "Normal3f" in impl and name != "Normal3f":
        t = m.group(1)
        return "Normal3f", ["%s(%s)" % (NORM[t], x) for x in comps(params, 3)]
    m = re.match(r"^Rect([sifd])(v?)$", name)
    if m and "Rectf" in impl and name != "Rectf":
        ps = split_params(params)
        if m.group(2):
            a, b = ps[0][1], ps[1][1]
            return "Rectf", ["(GLfloat)%s[0]" % a, "(GLfloat)%s[1]" % a, "(GLfloat)%s[0]" % b, "(GLfloat)%s[1]" % b]
        return "Rectf", ["(GLfloat)" + nm for _, nm in ps]
    m = re.match(r"^(Translate|Scale|Rotate)d$", name)
    if m and m.group(1) + "f" in impl:
        return m.group(1) + "f", ["(GLfloat)" + nm for _, nm in split_params(params)]
    m = re.match(r"^(Load|Mult)Matrixd$", name)
    if m and m.group(1) + "Matrixf" in impl:
        return m.group(1) + "Matrixf", None     # converted through a float copy
    if name == "PixelStoref" and "PixelStorei" in impl:
        return "PixelStorei", ["pname", "(GLint)param"]
    # the GL 1.1 completion (docs/plans/gl11-plan.md 3.1)
    m = re.match(r"^RasterPos([234])([sifd])(v?)$", name)
    if m and "RasterPos4f" in impl and name != "RasterPos4f":
        n = int(m.group(1))
        return "RasterPos4f", ["(GLfloat)" + x for x in comps(params, n)] + ["0.0f", "0.0f", "0.0f", "1.0f"][n:]
    m = re.match(r"^Index(d|f|i|s|ub)(v?)$", name)
    if m and "Indexf" in impl and name != "Indexf":
        return "Indexf", ["(GLfloat)" + comps(params, 1)[0]]     # an index is no colour: not normalised (2.7)
    m = re.match(r"^EvalCoord([12])([df])(v?)$", name)
    if m and "EvalCoord%sf" % m.group(1) in impl and name != "EvalCoord%sf" % m.group(1):
        n = int(m.group(1))
        return "EvalCoord%df" % n, ["(GLfloat)" + x for x in comps(params, n)]
    m = re.match(r"^MapGrid([12])d$", name)
    if m and "MapGrid%sf" % m.group(1) in impl:
        return "MapGrid%sf" % m.group(1), [("(GLfloat)" + nm) if t == "GLdouble" else nm for t, nm in split_params(params)]
    if name == "PixelTransferi" and "PixelTransferf" in impl:
        return "PixelTransferf", ["pname", "(GLfloat)param"]
    if name == "EdgeFlagv" and "EdgeFlag" in impl:
        return "EdgeFlag", ["flag[0]"]
    return None


def derive_ext(name, params, impl):
    """(target, argument list) for an extension entry derived from an implemented one, or None"""
    m = re.match(r"^MultiTexCoord([1234])([sifd])(v?)ARB$", name)
    if m and "MultiTexCoord4fARB" in impl and name != "MultiTexCoord4fARB":
        n = int(m.group(1))
        ps = split_params(params)
        if m.group(3):
            c = ["%s[%d]" % (ps[1][1], k) for k in range(n)]
        else:
            c = [nm for _, nm in ps[1:]]
        return "MultiTexCoord4fARB", [ps[0][1]] + ["(GLfloat)" + x for x in c] + ["0.0f", "0.0f", "0.0f", "1.0f"][n:]
    if name == "DrawRangeElementsEXT" and "DrawRangeElements" in impl:
        return "DrawRangeElements", [nm for _, nm in split_params(params)]
    return None


def unclash(params):
    """a parameter named c (glIndex*, glClearIndex) is c_ in the generated code:
    c is the context there"""
    if params == "void":
        return params
    return ", ".join(re.sub(r"(\W)c$", r"\1c_", p) for p in params.split(", "))


def gen(ents, impl, outdir, xents=()):
    ents = [(n, r, unclash(p)) for n, r, p in ents]
    xents = [(n, r, unclash(p), x) for n, r, p, x in xents]
    impl_set = set(impl)
    names = [n for n, _, _ in ents]
    xnames = [n for n, _, _, _ in xents]
    for n in impl:
        if n not in names and n not in xnames:
            raise SystemExit("gl_impl.in: %s is not a GL 1.1 entry nor one of glext.in" % n)
    h = ["/* SPDX-License-Identifier: MIT */"]
    h.append("/* gl_entries.h - GENERATED by tools/gen/gldispatch.py from gl/gen/gl11.in and")
    h.append(" * gl/gen/gl_impl.in; do not edit (rule 4: regenerate, commit both). */")
    h.append("#ifndef NV50_GL_ENTRIES_H")
    h.append("#define NV50_GL_ENTRIES_H")
    h.append("")
    h.append('#include "glapi.h"')
    h.append("")
    h.append("struct gl_context;")
    h.append("")
    h.append("enum gl_entry {")
    for i, n in enumerate(names):
        h.append("    GL_E_%s = %d," % (n, i))
    h.append("    GL_E_COUNT = %d" % COUNT)
    h.append("};")
    h.append("")
    h.append("/* the entry points in GLDISPATCHTABLE order, and their names (\"glNewList\", ...) */")
    h.append("extern const gl_proc gl_entry_table[GL_E_COUNT];")
    h.append("extern const char *const gl_entry_names[GL_E_COUNT];")
    h.append("/* entries with a gli_ function (gl_impl.in) or derived from one: 1, a generated stub: 0. A")
    h.append(" * gli_ skeleton that still calls gl_stub_hit counts as 1: the open entries are")
    h.append(" * the gl_stub_hit calls in gl/'s files (docs/plans/gl11-plan.md 3.1) */")
    h.append("extern const unsigned char gl_entry_implemented[GL_E_COUNT];")
    h.append("")
    h.append("/* one pointer type per entry (the scenes and the shells call through these) */")
    for n, r, p in ents:
        h.append("typedef %s (GLAPIENTRY *gl_pfn_%s)(%s);" % (r, n, p))
    h.append("")
    h.append("/* what gl/ implements: the entry's parameters after the context */")
    for n, r, p in ents:
        if n in impl_set:
            pp = "struct gl_context *c" + ("" if p == "void" else ", " + p)
            h.append("%s gli_%s(%s);" % (r, n, pp))
    h.append("")
    h.append("/* the extension entries (glext.in): handed out by name only while gl/caps.c")
    h.append(" * reports the extension of gl_ext_exts (rule 1) */")
    h.append("enum gl_xentry {")
    for i, (n, _, _, _) in enumerate(xents):
        h.append("    GL_X_%s = %d," % (n, i))
    h.append("    GL_X_COUNT = %d" % len(xents))
    h.append("};")
    h.append("extern const gl_proc gl_ext_table[GL_X_COUNT + 1];")
    h.append("extern const char *const gl_ext_names[GL_X_COUNT + 1];   /* \"glActiveTextureARB\", ..., NULL */")
    h.append("extern const char *const gl_ext_exts[GL_X_COUNT + 1];    /* \"GL_ARB_multitexture\", ... */")
    h.append("")
    for n, r, p, _ in xents:
        h.append("typedef %s (GLAPIENTRY *gl_pfn_%s)(%s);" % (r, n, p))
    h.append("")
    for n, r, p, _ in xents:
        if n in impl_set:
            pp = "struct gl_context *c" + ("" if p == "void" else ", " + p)
            h.append("%s gli_%s(%s);" % (r, n, pp))
    h.append("")
    h.append("#endif")

    c = ["/* SPDX-License-Identifier: MIT */"]
    c.append("/* gl_entries.c - GENERATED by tools/gen/gldispatch.py from gl/gen/gl11.in and")
    c.append(" * gl/gen/gl_impl.in; do not edit (rule 4: regenerate, commit both).")
    c.append(" *")
    c.append(" * Every entry takes the current context (gl_cur: one process-wide pointer,")
    c.append(" * docs/history/plans/opengl-plan.md 4.7) and does nothing without one; it")
    c.append(" * leaves its number in gl_entry_cur (an extension entry GL_E_COUNT + its own),")
    c.append(" * which names the entry in the log line of a GL error (gl/util.c gl_error). */")
    c.append('#include "gl_int.h"')
    c.append("")
    state = []
    for n, r, p in ents:
        ps = split_params(p)
        call = ", ".join(nm for _, nm in ps)
        ret0 = "" if r == "void" else "0"
        head = "static %s GLAPIENTRY e_%s(%s)" % (r, n, p)
        if n in impl_set:
            c.append(head)
            c.append("{")
            c.append("    struct gl_context *c = gl_cur;")
            c.append("    gl_entry_cur = GL_E_%s;" % n)
            if r == "void":
                c.append("    if (c) gli_%s(c%s);" % (n, (", " + call) if call else ""))
            else:
                c.append("    return c ? gli_%s(c%s) : %s;" % (n, (", " + call) if call else "", ret0))
            c.append("}")
            state.append(1)
        else:
            d = derive(n, p, impl_set)
            if d:
                tgt, args = d
                c.append(head)
                c.append("{")
                c.append("    struct gl_context *c = gl_cur;")
                c.append("    gl_entry_cur = GL_E_%s;" % n)
                if args is None:        # (Load|Mult)Matrixd
                    c.append("    GLfloat f[16];")
                    c.append("    int k;")
                    c.append("    if (!c) return;")
                    c.append("    for (k = 0; k < 16; k++) f[k] = (GLfloat)%s[k];" % ps[0][1])
                    c.append("    gli_%s(c, f);" % tgt)
                else:
                    c.append("    if (c) gli_%s(c, %s);" % (tgt, ", ".join(args)))
                c.append("}")
                state.append(1)
            else:
                c.append(head)
                c.append("{")
                c.append("    gl_stub_hit(GL_E_%s);" % n)
                if r != "void":
                    c.append("    return %s;" % ret0)
                c.append("}")
                state.append(0)
        c.append("")
    c.append("const gl_proc gl_entry_table[GL_E_COUNT] = {")
    for n in names:
        c.append("    (gl_proc)e_%s," % n)
    c.append("};")
    c.append("")
    c.append("const char *const gl_entry_names[GL_E_COUNT] = {")
    for n in names:
        c.append('    "gl%s",' % n)
    c.append("};")
    c.append("")
    c.append("const unsigned char gl_entry_implemented[GL_E_COUNT] = {")
    for i in range(0, COUNT, 32):
        c.append("    " + ", ".join(str(s) for s in state[i:i + 32]) + ",")
    c.append("};")
    c.append("")
    c.append("/* ---- the extension entries (glext.in) */")
    c.append("")
    nderx = 0
    for n, r, p, _ in xents:
        ps = split_params(p)
        call = ", ".join(nm for _, nm in ps)
        c.append("static %s GLAPIENTRY x_%s(%s)" % (r, n, p))
        c.append("{")
        c.append("    struct gl_context *c = gl_cur;")
        c.append("    gl_entry_cur = GL_E_COUNT + GL_X_%s;" % n)
        if n in impl_set:
            if r == "void":
                c.append("    if (c) gli_%s(c%s);" % (n, (", " + call) if call else ""))
            else:
                c.append("    return c ? gli_%s(c%s) : 0;" % (n, (", " + call) if call else ""))
        else:
            d = derive_ext(n, p, impl_set)
            if not d:
                raise SystemExit("glext.in: %s is neither implemented (gl_impl.in) nor derived" % n)
            nderx += 1
            c.append("    if (c) gli_%s(c, %s);" % (d[0], ", ".join(d[1])))
        c.append("}")
        c.append("")
    c.append("const gl_proc gl_ext_table[GL_X_COUNT + 1] = {")
    for n, _, _, _ in xents:
        c.append("    (gl_proc)x_%s," % n)
    c.append("    NULL")
    c.append("};")
    c.append("")
    c.append("const char *const gl_ext_names[GL_X_COUNT + 1] = {")
    for n, _, _, _ in xents:
        c.append('    "gl%s",' % n)
    c.append("    NULL")
    c.append("};")
    c.append("")
    c.append("const char *const gl_ext_exts[GL_X_COUNT + 1] = {")
    for _, _, _, x in xents:
        c.append('    "%s",' % x)
    c.append("    NULL")
    c.append("};")
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, "gl_entries.h"), "w") as f:
        f.write("\n".join(h) + "\n")
    with open(os.path.join(outdir, "gl_entries.c"), "w") as f:
        f.write("\n".join(c) + "\n")
    nimpl = len([n for n in impl if n in names])
    print("gldispatch: %d entries, %d implemented, %d derived, %d stubs; %d extension entries, %d derived" %
          (COUNT, nimpl, sum(state) - nimpl, COUNT - sum(state), len(xents), nderx))


# ------------------------------------------------------------------ check-ref

def check_ref(repo):
    bad = 0
    ents = read_in(os.path.join(repo, "gl/gen/gl11.in"))
    gldrv = os.path.join(repo, "ref/mesa/src/gallium/frontends/wgl/gldrv.h")
    glfuncs = os.path.join(repo, "ref/reactos/dll/opengl/opengl32/glfuncs.h")
    glh = os.path.join(repo, "ref/mesa/include/GL/gl.h")
    for p in (gldrv, glfuncs, glh):
        if not os.path.exists(p):
            print("gldispatch check-ref: SKIP (no %s; tools/gen/fetch-refs.sh)" % p)
            return 0
    mesa = extract(gldrv)
    if mesa != ents:
        bad += 1
        print("gldispatch check-ref: FAIL gl11.in differs from gldrv.h")
        for i, (a, b) in enumerate(zip(mesa, ents)):
            if a != b:
                print("  %d: gldrv.h %s, gl11.in %s" % (i, a, b))
                break
    else:
        print("gldispatch check-ref: gl11.in = gldrv.h's GLDISPATCHTABLE (%d entries)" % len(ents))
    rx = re.compile(r"^USE_GL_FUNC(?:_RET)?\((\w+),.*,\s*(\d+),\s*(\d+)\)\s*$")
    ros = {}
    with open(glfuncs, encoding="latin-1") as f:
        for line in f:
            m = rx.match(line.strip())
            if m:
                ros[int(m.group(2))] = (m.group(1), int(m.group(3)))
    n_ok = 0
    for i, (n, r, p) in enumerate(ents):
        if i not in ros:
            bad += 1
            print("gldispatch check-ref: FAIL ReactOS has no entry at offset %d (%s)" % (i, n))
            continue
        rn, rs = ros[i]
        if rn != n or rs != stack_bytes(p):
            bad += 1
            print("gldispatch check-ref: FAIL offset %d: gl11.in %s (%d stack bytes), ReactOS %s (%d)" %
                  (i, n, stack_bytes(p), rn, rs))
        else:
            n_ok += 1
    print("gldispatch check-ref: %d of %d entries match ReactOS's opengl32 (name, offset, x86 stack bytes)" %
          (n_ok, len(ents)))
    # the extension entries against Mesa's GL/glext.h (and gl.h): the prototype
    # with the same return and parameter types and names (GLvoid read as void),
    # and the extension's #define
    xents = read_ext(os.path.join(repo, "gl/gen/glext.in"))
    if xents:
        protos, extdefs = {}, set()
        prx = re.compile(r"^GLAPI\s+(.+?)\s+(?:GL)?APIENTRY\s+gl(\w+)\s*\((.*)\)\s*;")   # gl.h: GLAPIENTRY
        for hp in (glh, os.path.join(repo, "ref/mesa/include/GL/glext.h")):
            with open(hp, encoding="latin-1") as f:
                for line in f:
                    m = prx.match(line.strip())
                    if m and m.group(2) not in protos:
                        protos[m.group(2)] = (norm_ret(m.group(1)), norm_params(m.group(3)))
                    m = re.match(r"^#define\s+(GL_[A-Z0-9]+_\w+)\s+1\s*$", line)
                    if m:
                        extdefs.add(m.group(1))

        def novoid(t):
            return t.replace("GLvoid", "void")
        nx = 0
        for n, r, p, x in xents:
            if n not in protos:
                bad += 1
                print("gldispatch check-ref: FAIL glext.in gl%s has no prototype in GL/glext.h" % n)
                continue
            mr, mp = protos[n]
            if novoid(norm_ret(r)) != novoid(mr) or novoid(norm_params(p)) != novoid(mp):
                bad += 1
                print("gldispatch check-ref: FAIL glext.in gl%s: %s (%s), GL/glext.h %s (%s)" % (n, r, p, mr, mp))
                continue
            if x not in extdefs:
                bad += 1
                print("gldispatch check-ref: FAIL glext.in gl%s: extension %s is not defined in GL/glext.h" % (n, x))
                continue
            nx += 1
        print("gldispatch check-ref: %d of %d extension entries of glext.in match GL/glext.h" % (nx, len(xents)))
    # our enum values against Mesa's GL/gl.h (and glext.h for the few later names)
    ref = {}
    for hp in (glh, os.path.join(repo, "ref/mesa/include/GL/glext.h")):
        with open(hp, encoding="latin-1") as f:
            for line in f:
                m = re.match(r"^#define\s+(GL_\w+)\s+(0x[0-9A-Fa-f]+|\d+)\b", line)
                if m and m.group(1) not in ref:
                    ref[m.group(1)] = int(m.group(2), 0)
    mine = 0
    with open(os.path.join(repo, "gl/glapi.h")) as f:
        for line in f:
            m = re.match(r"^#define\s+(GL_\w+)\s+(0x[0-9A-Fa-f]+|\d+)u?\b", line)
            if not m:
                continue
            nm, v = m.group(1), int(m.group(2).rstrip("u"), 0)
            if nm not in ref:
                bad += 1
                print("gldispatch check-ref: FAIL gl/glapi.h %s is not in GL/gl.h or glext.h" % nm)
            elif ref[nm] != v:
                bad += 1
                print("gldispatch check-ref: FAIL gl/glapi.h %s = 0x%x, GL/gl.h 0x%x" % (nm, v, ref[nm]))
            else:
                mine += 1
    print("gldispatch check-ref: %d enum values of gl/glapi.h equal Mesa's GL/gl.h" % mine)
    return 1 if bad else 0


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "extract":
        write_in(extract(sys.argv[2]), sys.stdout)
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "gen":
        ents = read_in(os.path.join(sys.argv[2], "gl11.in"))
        impl = read_impl(os.path.join(sys.argv[2], "gl_impl.in"))
        gen(ents, impl, sys.argv[3], read_ext(os.path.join(sys.argv[2], "glext.in")))
        return 0
    if len(sys.argv) >= 2 and sys.argv[1] == "check-ref":
        return check_ref(sys.argv[2] if len(sys.argv) > 2 else ".")
    sys.stderr.write(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
