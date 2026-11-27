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
               (the MultiTexCoord*ARB forms, DrawRangeElementsEXT; GL 1.3's core
               multitexture names to the ARB functions, the EXT 3D names to the
               core ones, the d transposes to the f ones, GL_ARB_texture_compression's
               ARB names to the core compressed ones, glSampleCoverageARB to
               glSampleCoverage; GL 1.4's secondary colour forms to
               glSecondaryColor3f, its fog coordinate forms to glFogCoordf,
               its window position forms to glWindowPos3f, glPointParameteri(v)
               to the f forms, the other EXT and ARB names of 1.4 to their
               core functions). gl/caps.c hands one
               out (DrvGetProcAddress) only while it reports the entry's
               extension (rule 1); the column GL_VERSION_1_2, GL_VERSION_1_3
               or GL_VERSION_1_4 names a core entry, handed out while that version is in force
               (gl_caps_core); names joined by | hand it out while any of
               them is (DrawRangeElements: the EXT row or GL 1.2). `check-ref` compares every signature with
               ref/mesa's GL/gl.h and GL/glext.h.
  gl_list.in   display lists (GL 1.1 5.4): what each name of gl_impl.in does
               between glNewList and glEndList,
               "<Name>\\t<class>[\\t<param>:<count> ...]": `fixed` (compiled; saver
               and replay generated, the pointer parameters named copied by
               their counts), `custom` (compiled; saver and replay hand-written
               in gl/list.c) or `now` (executed at once, never compiled). The
               file's head has the details.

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
               The entry of a compiled command (gl_list.in), and every entry
               derived from it, goes through l_<Name>: while a list is
               compiled (c->list.compiling) it calls gl_ls_<Name> first and
               returns if that says so (GL_COMPILE).
  gl_list.h    the list opcodes GL_LO_<Name> of the compiled commands in
               gl_list.in's order, the savers' prototypes, what the generated
               code takes from gl/list.c
  gl_list.c    the savers gl_ls_<Name> of the `fixed` commands, their replay
               (gl_list_replay_fixed), the opcodes' names and entries

Usage:
  gldispatch.py extract GLDRV_H > gl/gen/gl11.in
  gldispatch.py gen IN_DIR OUT_DIR          (gl11.in + gl_impl.in + glext.in + gl_list.in -> the four files)
  gldispatch.py check-ref [REPO]            (gl11.in against ref/mesa and ref/reactos,
                                             glext.in against ref/mesa's GL/glext.h,
                                             gl/glapi.h's enums against ref/mesa's GL/gl.h,
                                             gl/wgl.h's values against ref/mesa's GL/wglext.h)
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
        # 1.2.1 3.6.1: a boolean parameter is GL_TRUE for any value but 0, an integer one is
        # rounded to the nearest integer (pixel.c gl_px_store_param), not truncated
        return "PixelStorei", ["pname", "gl_px_store_param(pname, param)"]
    # the GL 1.1 completion (docs/history/plans/gl11-plan.md 3.1)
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
    # GL 1.2 and 1.3 (docs/history/plans/gl13-plan.md 3.3): the core multitexture names are the
    # ARB functions, the EXT 3D names the core ones, the d transposes the f ones
    m = re.match(r"^MultiTexCoord([1234])([sifd])(v?)$", name)
    if m and "MultiTexCoord4fARB" in impl:
        n = int(m.group(1))
        ps = split_params(params)
        if m.group(3):
            c = ["%s[%d]" % (ps[1][1], k) for k in range(n)]
        else:
            c = [nm for _, nm in ps[1:]]
        return "MultiTexCoord4fARB", [ps[0][1]] + ["(GLfloat)" + x for x in c] + ["0.0f", "0.0f", "0.0f", "1.0f"][n:]
    m = re.match(r"^(Active|ClientActive)Texture$", name)
    if m and name + "ARB" in impl:
        return name + "ARB", [nm for _, nm in split_params(params)]
    m = re.match(r"^(TexImage3D|TexSubImage3D)EXT$", name)
    if m and m.group(1) in impl:
        # glTexImage3DEXT's internalformat is a GLenum, glTexImage3D's a GLint
        return m.group(1), [("(GLint)" + nm) if nm == "internalformat" else nm for _, nm in split_params(params)]
    m = re.match(r"^(Load|Mult)TransposeMatrixd$", name)
    if m and m.group(1) + "TransposeMatrixf" in impl:
        return m.group(1) + "TransposeMatrixf", None     # converted through a float copy
    # GL_ARB_texture_compression (docs/history/plans/s3tc-plan.md 3.3): the ARB names of
    # the compressed commands are the core ones
    m = re.match(r"^((?:Get)?Compressed\w+)ARB$", name)
    if m and m.group(1) in impl:
        return m.group(1), [nm for _, nm in split_params(params)]
    # GL_ARB_multisample (docs/history/plans/msaa-plan.md 3.4): glSampleCoverageARB is GL 1.3's
    # glSampleCoverage (compiled into lists as it is)
    if name == "SampleCoverageARB" and "SampleCoverage" in impl:
        return "SampleCoverage", [nm for _, nm in split_params(params)]
    # GL 1.4 (docs/history/plans/gl14-plan.md 3.3): the secondary colour forms, core and EXT, are
    # glSecondaryColor3f (the integer ones by table 2.6's conversion, as glColor3*); the fog
    # coordinate forms glFogCoordf; the window position forms, core and ARB, glWindowPos3f
    # (the 2-forms with z 0; integers are no colours: not normalised); glPointParameteri
    # glPointParameterf and glPointParameteriv glPointParameterfv through a float copy of
    # the values pname has (one, three for the attenuation); the other EXT and ARB names
    # their core functions
    m = re.match(r"^SecondaryColor3(b|s|i|f|d|ub|us|ui)(v?)(EXT)?$", name)
    if m and "SecondaryColor3f" in impl and name != "SecondaryColor3f":
        return "SecondaryColor3f", ["%s(%s)" % (NORM[m.group(1)], x) for x in comps(params, 3)]
    m = re.match(r"^FogCoord(f|d)(v?)(EXT)?$", name)
    if m and "FogCoordf" in impl and name != "FogCoordf":
        return "FogCoordf", ["(GLfloat)" + comps(params, 1)[0]]
    m = re.match(r"^WindowPos([23])(s|i|f|d)(v?)(ARB)?$", name)
    if m and "WindowPos3f" in impl and name != "WindowPos3f":
        n = int(m.group(1))
        return "WindowPos3f", ["(GLfloat)" + x for x in comps(params, n)] + ["0.0f"] * (3 - n)
    if name == "PointParameteri" and "PointParameterf" in impl:
        return "PointParameterf", ["pname", "(GLfloat)param"]
    if name == "PointParameteriv" and "PointParameterfv" in impl:
        return "PointParameterfv", POINT_IV
    m = re.match(r"^(PointParameterfv?)(ARB|EXT)$", name)
    if m and m.group(1) in impl:
        return m.group(1), [nm for _, nm in split_params(params)]
    m = re.match(r"^(BlendColor|BlendEquation|BlendFuncSeparate|MultiDrawArrays|MultiDrawElements|FogCoordPointer|"
                 r"SecondaryColorPointer)EXT$", name)
    if m and m.group(1) in impl:
        return m.group(1), [nm for _, nm in split_params(params)]
    return None


# derive_ext's mark for glPointParameteriv: its values converted into a float copy
POINT_IV = "pointiv"


# ------------------------------------------------------------------ display lists

def read_list(path):
    """gl_list.in: {name: (class, {param: count expression})} and the names in file order"""
    out, order = {}, []
    with open(path) as f:
        for line in f:
            line = line.split("#", 1)[0].rstrip()
            if not line.strip():
                continue
            fs = [x.strip() for x in line.split("\t") if x.strip()]
            name, cls = fs[0], fs[1] if len(fs) > 1 else ""
            if cls not in ("fixed", "custom", "now"):
                raise SystemExit("gl_list.in: %s: class '%s' is none of fixed, custom, now" % (name, cls))
            if name in out:
                raise SystemExit("gl_list.in: %s stands twice" % name)
            counts = {}
            for x in fs[2:]:
                if cls != "fixed" or ":" not in x:
                    raise SystemExit("gl_list.in: %s: '%s' is no <param>:<count> of a fixed entry" % (name, x))
                k, v = x.split(":", 1)
                counts[k.strip()] = v.strip()
            out[name] = (cls, counts)
            order.append(name)
    return out, order


# how an argument is kept in a node: an integer or a float in one word, a double in two
LS_INT = ("GLenum", "GLuint", "GLbitfield", "GLint", "GLsizei", "GLboolean", "GLubyte", "GLushort", "GLbyte",
          "GLshort")
LS_FLT = ("GLfloat", "GLclampf")
LS_DBL = ("GLdouble", "GLclampd")
LS_MAXD = 16                     # most doubles a pointer parameter of a fixed entry has (replayed from a local)


def gen_list(sigs, lst, order, entry_of, outdir):
    """gl_list.h and gl_list.c. sigs: {name: (return type, parameters)} of the
    table's and the extension entries; entry_of: {name: its gl_entry_cur number
    as a C expression}. Returns the compiled names."""
    comp = [n for n in order if lst[n][0] != "now"]
    for n in comp:
        if sigs[n][0] != "void":
            raise SystemExit("gl_list.in: %s returns a value: it cannot be compiled (5.4)" % n)
    lnf = set()
    protos, rep = [], []
    c = ["/* SPDX-License-Identifier: MIT */"]
    c.append("/* gl_list.c - GENERATED by tools/gen/gldispatch.py from gl/gen/gl_list.in (the")
    c.append(" * signatures from gl11.in and glext.in); do not edit (rule 4: regenerate, commit both).")
    c.append(" *")
    c.append(" * Display lists (GL 1.1 5.4; gl/list.c): the savers of the `fixed` commands and their")
    c.append(" * replay. A node holds the scalar arguments in order (a double in two words), then for")
    c.append(" * each pointer parameter its element count and the elements. */")
    c.append('#include "gl_int.h"')
    c.append('#include "gen/gl_list.h"')
    c.append("")
    for n in comp:
        ret, params = sigs[n]
        cls, counts = lst[n]
        pp = "struct gl_context *c" + ("" if params == "void" else ", " + params)
        protos.append("int gl_ls_%s(%s);" % (n, pp))
        if cls != "fixed":
            continue
        ps = split_params(params)
        scal, ptrs = [], []
        off = 0
        for t, nm in ps:
            if t.endswith("*"):
                if nm not in counts:
                    raise SystemExit("gl_list.in: %s: pointer parameter %s has no count" % (n, nm))
                et = t.replace("const", "").replace("*", "").strip()
                if et not in LS_INT + LS_FLT + LS_DBL:
                    raise SystemExit("gl_list.in: %s: %s points at %s" % (n, nm, et))
                cnt = counts[nm]
                if et in LS_DBL and cnt.isdigit() and int(cnt) > LS_MAXD:
                    raise SystemExit("gl_list.in: %s: more than %d doubles" % (n, LS_MAXD))
                lnf.update(re.findall(r"\bgl_ln_\w+", cnt))
                ptrs.append((t, nm, et, cnt))
            elif t in LS_INT:
                scal.append((t, nm, "i", off))
                off += 1
            elif t in LS_FLT:
                scal.append((t, nm, "f", off))
                off += 1
            elif t in LS_DBL:
                scal.append((t, nm, "d", off))
                off += 2
            else:
                raise SystemExit("gl_list.in: %s: parameter %s of type %s" % (n, nm, t))
        for k in counts:
            if k not in [nm for _, nm, _, _ in ptrs]:
                raise SystemExit("gl_list.in: %s has no pointer parameter %s" % (n, k))

        def pwords(i):
            return "1u + (%%s * (u32)sizeof(%s) + 3u) / 4u" % ptrs[i][2]
        # ---- the saver
        c.append("int gl_ls_%s(%s)" % (n, pp))
        c.append("{")
        c.append("    u32 *l_p;")
        if ptrs:
            c.append("    u32 *l_q;")
            for i, (t, nm, et, cnt) in enumerate(ptrs):
                c.append("    u32 l_n%d = (u32)(%s);" % (i, cnt))
            c.append("    if (%s) return GL_LS_DONE(c);" % " || ".join("!%s" % nm for _, nm, _, _ in ptrs))
            c.append("    if (%s) {" % " || ".join("l_n%d > GL_LS_NMAX" % i for i in range(len(ptrs))))
            c.append("        gl_list_node(c, GL_LO_%s, ~0u);" % n)
            c.append("        return GL_LS_DONE(c);")
            c.append("    }")
        words = ["%du" % off] + [pwords(i) % ("l_n%d" % i) for i in range(len(ptrs))]
        c.append("    if (!(l_p = gl_list_node(c, GL_LO_%s, %s))) return GL_LS_DONE(c);" % (n, " + ".join(words)))
        for t, nm, k, o in scal:
            if k == "i":
                c.append("    l_p[%d] = (u32)%s;" % (o, nm))
            elif k == "f":
                c.append("    l_p[%d] = gl_fui(%s);" % (o, nm))
            else:
                c.append("    memcpy(l_p + %d, &%s, sizeof(GLdouble));" % (o, nm))
        if ptrs:
            c.append("    l_q = l_p + %d;" % off)
            for i, (t, nm, et, cnt) in enumerate(ptrs):
                c.append("    l_q[0] = l_n%d;" % i)
                c.append("    memcpy(l_q + 1, %s, l_n%d * sizeof(%s));" % (nm, i, et))
                if i + 1 < len(ptrs):
                    c.append("    l_q += %s;" % (pwords(i) % ("l_n%d" % i)))
        c.append("    return GL_LS_DONE(c);")
        c.append("}")
        c.append("")
        # ---- the replay: declarations, then the copies, then the call
        decl, stmt, args = [], [], {}
        for t, nm, k, o in scal:
            if k == "i":
                args[nm] = "(%s)a[%d]" % (t, o)
            elif k == "f":
                args[nm] = "gl_lf(a[%d])" % o
            else:
                decl.append("GLdouble d_%s;" % nm)
                stmt.append("memcpy(&d_%s, a + %d, sizeof(GLdouble));" % (nm, o))
                args[nm] = "d_%s" % nm
        for i, (t, nm, et, cnt) in enumerate(ptrs):
            if i == 0:
                decl.append("const u32 *q0 = a + %d;" % off)
            else:
                decl.append("const u32 *q%d = q%d + %s;" % (i, i - 1, pwords(i - 1) % ("q%d[0]" % (i - 1))))
            if et in LS_DBL:        # a double may not lie at a word's alignment: replayed from a copy
                decl.append("GLdouble v_%s[%d];" % (nm, LS_MAXD))
                stmt.append("memcpy(v_%s, q%d + 1, (q%d[0] < %du ? q%d[0] : %du) * sizeof(GLdouble));" %
                            (nm, i, i, LS_MAXD, i, LS_MAXD))
                args[nm] = "v_%s" % nm
            else:
                args[nm] = "(%s)(const void *)(q%d + 1)" % (t, i)
        call = "gli_%s(c%s);" % (n, "".join(", " + args[nm] for _, nm in ps))
        if decl:
            rep.append("    case GL_LO_%s: {" % n)
            rep.extend("        " + x for x in decl + stmt)
            rep.append("        " + call)
            rep.append("        return 1;")
            rep.append("    }")
        else:
            rep.append("    case GL_LO_%s: %s return 1;" % (n, call))
    c.append("int gl_list_replay_fixed(struct gl_context *c, u32 op, const u32 *a)")
    c.append("{")
    c.append("    switch (op) {")
    c.extend(rep)
    c.append("    }")
    c.append("    return 0;")
    c.append("}")
    c.append("")
    c.append("const char *const gl_lo_names[GL_LO_COUNT] = {")
    for n in comp:
        c.append('    "gl%s",' % n)
    c.append("};")
    c.append("")
    c.append("const unsigned short gl_lo_entry[GL_LO_COUNT] = {")
    for n in comp:
        c.append("    %s," % entry_of[n])
    c.append("};")
    c.append("")
    c.append("const unsigned char gl_lo_fixed[GL_LO_COUNT] = {")
    for i in range(0, len(comp), 32):
        c.append("    " + ", ".join("1" if lst[n][0] == "fixed" else "0" for n in comp[i:i + 32]) + ",")
    c.append("};")

    h = ["/* SPDX-License-Identifier: MIT */"]
    h.append("/* gl_list.h - GENERATED by tools/gen/gldispatch.py from gl/gen/gl_list.in (the")
    h.append(" * signatures from gl11.in and glext.in); do not edit (rule 4: regenerate, commit both).")
    h.append(" *")
    h.append(" * Display lists (GL 1.1 5.4; gl/list.c): the opcode of each compiled command and its")
    h.append(" * saver gl_ls_<Name>, which the generated entries call while c->list.compiling: 1, the")
    h.append(" * command is saved and not to be executed (GL_COMPILE); 0, the entry goes on to")
    h.append(" * gli_<Name> (GL_COMPILE_AND_EXECUTE). The `fixed` commands' savers and replay are")
    h.append(" * gl_list.c's, the `custom` ones' gl/list.c's. Include after gl_int.h. */")
    h.append("#ifndef NV50_GL_LIST_GEN_H")
    h.append("#define NV50_GL_LIST_GEN_H")
    h.append("")
    h.append("enum gl_lop {")
    for i, n in enumerate(comp):
        h.append("    GL_LO_%s = %d,%s" % (n, i, "" if lst[n][0] == "fixed" else "    /* custom */"))
    h.append("    GL_LO_COUNT = %d" % len(comp))
    h.append("};")
    h.append("")
    h.append("extern const char *const gl_lo_names[GL_LO_COUNT];       /* \"glBegin\", ... */")
    h.append("extern const unsigned short gl_lo_entry[GL_LO_COUNT];    /* the command's gl_entry_cur number */")
    h.append("extern const unsigned char gl_lo_fixed[GL_LO_COUNT];     /* 1: saver and replay generated */")
    h.append("")
    h.append("/* gl/list.c: a node of `words` argument words in the list being compiled; NULL: no")
    h.append(" * memory (the list is marked and glEndList says GL_OUT_OF_MEMORY) */")
    h.append("u32 *gl_list_node(struct gl_context *c, u32 op, u32 words);")
    h.append("/* what a saver returns: the command is not executed under GL_COMPILE */")
    h.append("#define GL_LS_DONE(c) ((c)->list.mode == GL_COMPILE)")
    h.append("/* most elements a pointer parameter copies into one node (more: no memory) */")
    h.append("#define GL_LS_NMAX 0x1000000u")
    h.append("static __inline GLfloat gl_lf(u32 u) { union { u32 u; GLfloat f; } x; x.u = u; return x.f; }")
    h.append("/* gl_list.c: replays a node of a `fixed` command (a: its argument words); 0: op is none */")
    h.append("int gl_list_replay_fixed(struct gl_context *c, u32 op, const u32 *a);")
    h.append("/* gl/list.c, for the tests: node i of list `name` (its opcode, its argument words and")
    h.append(" * where they are; NULL: no such node), the list's words and chunks (if asked) */")
    h.append("const u32 *gl_list_peek(const struct gl_context *c, GLuint name, u32 i, u32 *op, u32 *words, u32 *total,")
    h.append("                        u32 *chunks);")
    h.append("")
    h.append("/* the savers: gl_list.c's for the fixed commands, gl/list.c's for the custom ones */")
    h.extend(protos)
    h.append("")
    h.append("/* gl/list.c: the values a v form copies for pname: what the command itself reads of its")
    h.append(" * array (a name it does not know is refused by the command when the list runs) */")
    for f in sorted(lnf):
        h.append("u32 %s(GLenum pname);" % f)
    h.append("")
    h.append("#endif")
    with open(os.path.join(outdir, "gl_list.h"), "w") as f:
        f.write("\n".join(h) + "\n")
    with open(os.path.join(outdir, "gl_list.c"), "w") as f:
        f.write("\n".join(c) + "\n")
    return comp


def unclash(params):
    """a parameter named c (glIndex*, glClearIndex) is c_ in the generated code:
    c is the context there"""
    if params == "void":
        return params
    return ", ".join(re.sub(r"(\W)c$", r"\1c_", p) for p in params.split(", "))


def gen(ents, impl, outdir, xents=(), lst=None, lorder=()):
    ents = [(n, r, unclash(p)) for n, r, p in ents]
    xents = [(n, r, unclash(p), x) for n, r, p, x in xents]
    impl_set = set(impl)
    names = [n for n, _, _ in ents]
    xnames = [n for n, _, _, _ in xents]
    for n in impl:
        if n not in names and n not in xnames:
            raise SystemExit("gl_impl.in: %s is not a GL 1.1 entry nor one of glext.in" % n)
    # display lists: every implemented entry has its class in gl_list.in
    lst = lst or {}
    for n in impl:
        if n not in lst:
            raise SystemExit("gl_list.in: %s of gl_impl.in is missing (fixed, custom or now)" % n)
    for n in lorder:
        if n not in impl_set:
            raise SystemExit("gl_list.in: %s is not in gl_impl.in" % n)
    sigs = dict((n, (r, p)) for n, r, p in ents)
    entry_of = dict((n, "GL_E_%s" % n) for n in names)
    for n, r, p, _ in xents:
        if n not in sigs:               # an extension entry that is none of the table's
            sigs[n] = (r, p)
            entry_of[n] = "GL_E_COUNT + GL_X_%s" % n
    comp = set(gen_list(sigs, lst, lorder, entry_of, outdir))

    def target(n):
        """what an entry calls for command n: through the list test if n is compiled"""
        return ("l_%s" if n in comp else "gli_%s") % n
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
    h.append(" * the gl_stub_hit calls in gl/'s files (docs/history/plans/gl11-plan.md 3.1) */")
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
    c.append('#include "gen/gl_list.h"')
    c.append("")
    c.append("/* ---- display lists (gl_list.in; GL 1.1 5.4): a compiled command while a list is")
    c.append(" * compiled is saved (gl_ls_, gl/list.c and gl_list.c), and executed unless the saver")
    c.append(" * says it is not to be (GL_COMPILE) */")
    c.append("")
    for n in lorder:
        if n not in comp:
            continue
        p = sigs[n][1]
        call = ", ".join(nm for _, nm in split_params(p))
        call = (", " + call) if call else ""
        c.append("static __inline void l_%s(struct gl_context *c%s)" % (n, "" if p == "void" else ", " + p))
        c.append("{")
        c.append("    if (c->list.compiling && gl_ls_%s(c%s)) return;" % (n, call))
        c.append("    gli_%s(c%s);" % (n, call))
        c.append("}")
        c.append("")
    c.append("/* ---- the entries */")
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
                c.append("    if (c) %s(c%s);" % (target(n), (", " + call) if call else ""))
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
                    c.append("    %s(c, f);" % target(tgt))
                else:
                    c.append("    if (c) %s(c, %s);" % (target(tgt), ", ".join(args)))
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
        d = None
        if n not in impl_set:
            d = derive_ext(n, p, impl_set)
            if not d:
                raise SystemExit("glext.in: %s is neither implemented (gl_impl.in) nor derived" % n)
            nderx += 1
        c.append("static %s GLAPIENTRY x_%s(%s)" % (r, n, p))
        c.append("{")
        c.append("    struct gl_context *c = gl_cur;")
        if d and d[1] is None:          # (Load|Mult)TransposeMatrixd: through a float copy
            c.append("    GLfloat f[16];")
            c.append("    int k;")
        if d and d[1] == POINT_IV:      # glPointParameteriv: the values pname has, as floats
            c.append("    GLfloat f[3] = { 0.0f, 0.0f, 0.0f };")
        c.append("    gl_entry_cur = GL_E_COUNT + GL_X_%s;" % n)
        if not d:
            if r == "void":
                c.append("    if (c) %s(c%s);" % (target(n), (", " + call) if call else ""))
            else:
                c.append("    return c ? gli_%s(c%s) : 0;" % (n, (", " + call) if call else ""))
        elif d[1] is None:
            c.append("    if (!c) return;")
            c.append("    for (k = 0; k < 16; k++) f[k] = (GLfloat)%s[k];" % ps[0][1])
            c.append("    %s(c, f);" % target(d[0]))
        elif d[1] == POINT_IV:
            # 1.4 3.3: GL_POINT_DISTANCE_ATTENUATION has three values, the other names one
            # (Mesa's _mesa_PointParameteriv); a NULL array goes on as NULL
            c.append("    if (!c) return;")
            c.append("    if (params) {")
            c.append("        f[0] = (GLfloat)params[0];")
            c.append("        if (pname == GL_POINT_DISTANCE_ATTENUATION) {")
            c.append("            f[1] = (GLfloat)params[1];")
            c.append("            f[2] = (GLfloat)params[2];")
            c.append("        }")
            c.append("    }")
            c.append("    %s(c, pname, params ? f : NULL);" % target(d[0]))
        else:
            c.append("    if (c) %s(c, %s);" % (target(d[0]), ", ".join(d[1])))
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
    print("gldispatch: %d entries, %d implemented, %d derived, %d stubs; %d extension entries, %d derived; "
          "display lists: %d commands compiled (%d by generated savers), %d executed at once" %
          (COUNT, nimpl, sum(state) - nimpl, COUNT - sum(state), len(xents), nderx, len(comp),
           len([n for n in comp if lst[n][0] == "fixed"]), len(impl) - len(comp)))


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
            # a column of names joined by '|' (an entry that is a core one and an
            # extension's, glDrawRangeElements): each of them
            if any(one not in extdefs for one in x.split("|")):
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
    # the WGL attribute names and values of gl/wgl.h against Mesa's GL/wglext.h
    # (docs/history/plans/msaa-plan.md 3.4)
    wref = {}
    with open(os.path.join(repo, "ref/mesa/include/GL/wglext.h"), encoding="latin-1") as f:
        for line in f:
            m = re.match(r"^#define\s+(WGL_\w+)\s+(0x[0-9A-Fa-f]+|\d+)\b", line)
            if m and m.group(1) not in wref:
                wref[m.group(1)] = int(m.group(2), 0)
    wmine = 0
    with open(os.path.join(repo, "gl/wgl.h")) as f:
        for line in f:
            m = re.match(r"^#define\s+(WGL_\w+)\s+(0x[0-9A-Fa-f]+|\d+)u?\b", line)
            if not m:
                continue
            nm, v = m.group(1), int(m.group(2).rstrip("u"), 0)
            if nm not in wref:
                bad += 1
                print("gldispatch check-ref: FAIL gl/wgl.h %s is not in GL/wglext.h" % nm)
            elif wref[nm] != v:
                bad += 1
                print("gldispatch check-ref: FAIL gl/wgl.h %s = 0x%x, GL/wglext.h 0x%x" % (nm, v, wref[nm]))
            else:
                wmine += 1
    print("gldispatch check-ref: %d values of gl/wgl.h equal Mesa's GL/wglext.h" % wmine)
    return 1 if bad else 0


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "extract":
        write_in(extract(sys.argv[2]), sys.stdout)
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "gen":
        ents = read_in(os.path.join(sys.argv[2], "gl11.in"))
        impl = read_impl(os.path.join(sys.argv[2], "gl_impl.in"))
        lst, lorder = read_list(os.path.join(sys.argv[2], "gl_list.in"))
        gen(ents, impl, sys.argv[3], read_ext(os.path.join(sys.argv[2], "glext.in")), lst, lorder)
        return 0
    if len(sys.argv) >= 2 and sys.argv[1] == "check-ref":
        return check_ref(sys.argv[2] if len(sys.argv) > 2 else ".")
    sys.stderr.write(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
