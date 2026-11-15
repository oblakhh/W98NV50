#!/usr/bin/env python3
"""
gldispatch.py - the OpenGL 1.1 entry table of the ICD (docs/plans/opengl-plan.md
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

Output (committed, gl/gen/; `make test` regenerates into build/ and diffs):
  gl_entries.h the entry indices GL_E_<Name>, GL_E_COUNT, a pointer type
               gl_pfn_<Name> per entry, the prototypes of the gli_ functions
  gl_entries.c the 336 entry points: implemented ones call gli_<Name> with the
               current context; the families below are derived from one
               implemented entry (Vertex*, Color*, TexCoord*, Normal*, Rect*,
               the d forms of the matrix calls); every other entry is a stub
               that sets GL_INVALID_OPERATION and logs its name once
               (gl_stub_hit). Then the table in GLDISPATCHTABLE order and the
               names.

Usage:
  gldispatch.py extract GLDRV_H > gl/gen/gl11.in
  gldispatch.py gen IN_DIR OUT_DIR          (gl11.in + gl_impl.in -> the two files)
  gldispatch.py check-ref [REPO]            (gl11.in against ref/mesa and ref/reactos,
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
    return None


def gen(ents, impl, outdir):
    impl_set = set(impl)
    names = [n for n, _, _ in ents]
    for n in impl:
        if n not in names:
            raise SystemExit("gl_impl.in: %s is not a GL 1.1 entry" % n)
    h = []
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
    h.append("/* entries implemented by gl/ itself (gl_impl.in) or derived from one: 1, a stub: 0 */")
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
    h.append("#endif")

    c = []
    c.append("/* gl_entries.c - GENERATED by tools/gen/gldispatch.py from gl/gen/gl11.in and")
    c.append(" * gl/gen/gl_impl.in; do not edit (rule 4: regenerate, commit both).")
    c.append(" *")
    c.append(" * Every entry takes the current context (gl_cur: one process-wide pointer,")
    c.append(" * docs/plans/opengl-plan.md 4.7) and does nothing without one. */")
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
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, "gl_entries.h"), "w") as f:
        f.write("\n".join(h) + "\n")
    with open(os.path.join(outdir, "gl_entries.c"), "w") as f:
        f.write("\n".join(c) + "\n")
    print("gldispatch: %d entries, %d implemented, %d derived, %d stubs" %
          (COUNT, len(impl), sum(state) - len(impl), COUNT - sum(state)))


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
        gen(ents, impl, sys.argv[3])
        return 0
    if len(sys.argv) >= 2 and sys.argv[1] == "check-ref":
        return check_ref(sys.argv[2] if len(sys.argv) > 2 else ".")
    sys.stderr.write(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
