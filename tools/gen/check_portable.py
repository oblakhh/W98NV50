#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_portable.py - catch Open Watcom portability problems without Open Watcom.

Every rule below names the compiler behaviour that motivates it; the
behaviour itself is pinned by a probe in tools/gen/watcom_probes/ that
`make watcom-check` compiles with wcc386 and wcc. Evidence and the full
subset are in docs/toolchain.md. This script is the cheap, always-on half
(regexes over the source, comments and strings removed first); the
authoritative half is watcom-check, which compiles the real files.

Rules that the probes showed to be FALSE for Open Watcom 2 and that were
removed: "no // comments in headers" (probe line_comment: accepted even in
16-bit C89 mode), "use __inline, not inline" (probe inline_keyword: both
are keywords), "no designated initialisers" (probe designated_init:
accepted and laid out correctly, also out of order, nested and [index]).

Usage: python3 -I tools/gen/check_portable.py core shader pushbuf
Exits non-zero on any finding.
"""
import re
import sys
from pathlib import Path

# OS layer files may use host features; win9x_vxd.c is an intentional #error until phase 2;
# sim_os.c is Linux-only test infrastructure over tools/simgpu.
SKIP_FILES = {"linux_vfio.c", "win9x_vxd.c", "sim_os.c"}
SKIP_DIRS = {"tests", "interp", "sim"}   # Linux-only test oracles (see watcom_check.py)

FIXED = r"(?:u8|u16|u32|u64|s8|s16|s32|s64|gpu_addr|uptr|nv_bool|int|unsigned|long|char|short|float|double)"

# (name, regex, applies-to predicate, message). Predicates get (path, top-level dir, is_header).
RULES = [
    # wcc/wcc386 do not parse compound literals, in any -zastd mode: E1063 "Missing operand"
    # (probe compound_literal).
    ("compound literal",
     re.compile(r"\(\s*(?:const\s+)?(?:(?:struct|union)\s+\w+|" + FIXED + r"\s*\[\s*\w*\s*\])\s*\)\s*\{"),
     lambda p, top, h: True,
     "compound literals '(struct x){...}' are not parsed by Open Watcom (E1063 Missing operand)"),
    # wcc/wcc386 E1054: an automatic aggregate takes constant initialisers only
    # (probe nonconst_aggregate_init). Constant forms Watcom accepts are not flagged:
    # '{ 0 }', designators, casts, sizeof(...), &static_object, UPPER_CASE macros.
    ("non-constant aggregate initialiser", None, lambda p, top, h: True,
     "a local struct/array initialised from variables does not compile with Open Watcom (E1054); assign the members"),
    # wcc/wcc386 E1054: no variable-length arrays (probe vla). GCC's -Wvla only warns.
    ("variable-length array",
     re.compile(r"^[ \t]+(?:const\s+)?(?:struct\s+\w+|" + FIXED + r")[\w\s\*]*?\b\w+\s*\[\s*(?!sizeof\b)[a-z_]\w*[^\]]*\]\s*;", re.M),
     lambda p, top, h: True,
     "variable-length arrays do not compile with Open Watcom (E1054)"),
    # _Static_assert is not a keyword in Open Watcom 2: it parses as a call (probe static_assert).
    ("_Static_assert", re.compile(r"\b_?[Ss]tatic_assert\s*\("), lambda p, top, h: True,
     "_Static_assert does not compile with Open Watcom; use typedef char name[(cond) ? 1 : -1]"),
    # wcc386's <stdint.h> makes uint32_t 'unsigned int' while types.h's u32 is 'unsigned long':
    # mixing the two pointer types is an error, E1176 (probe stdint_u32_mismatch).
    ("<stdint.h>", re.compile(r"#\s*include\s*<(?:stdint|inttypes)\.h>"),
     lambda p, top, h: p.name != "types.h",
     "include nv50core/types.h, not <stdint.h>: u32 and uint32_t are different types under wcc386 (E1176)"),
    # types.h provides no size_t under Watcom (no <stddef.h>), and Watcom does not predeclare
    # it (probe size_t_no_header). Applies to core/ and pushbuf/, which the VxD and nv50.drv
    # compile; shader/ is HAL-only and its .c files include <stdlib.h>.
    ("size_t", re.compile(r"\bsize_t\b"), lambda p, top, h: top in ("core", "pushbuf"),
     "size_t is undeclared in Watcom builds of core/ and pushbuf/; use u32"),
    # Open Watcom has no GCC builtins: __builtin_x compiles as an undeclared function (W131)
    # and fails at link time (probe builtin_expect).
    ("compiler builtin", re.compile(r"\b__builtin_\w+"), lambda p, top, h: True,
     "GCC builtins do not exist in Open Watcom (W131, then an undefined symbol)"),
    # Watcom's alloca references the C runtime (__GRO, stackavail), which the VxD does not
    # link (probe alloca_crt).
    ("alloca", re.compile(r"\balloca\s*\("), lambda p, top, h: True,
     "alloca pulls in Watcom C runtime symbols (__GRO, stackavail) that the VxD cannot link"),
    # A Linux-hosted wcc386 predefines __LINUX__/__UNIX__ unless -bt= is given, and -bt=nt
    # defines _WIN32 even for a VxD (probe host_macro): host macros say nothing reliable.
    ("host macro",
     re.compile(r"#\s*(?:el)?if.*\b(?:__linux__|__linux|__LINUX__|__unix__|__UNIX__|_WIN32|__WIN32__|__NT__|"
                r"__WINDOWS__|__WINDOWS_386__|_MSC_VER|__DOS__)\b"),
     lambda p, top, h: p.name != "types.h",
     "test NV50_HOST_LINUX, __WATCOMC__, __386__ or __MINGW32__, not host OS macros"),
    # The VxD links with 'option nodefaultlibs' and only clib3s's i8 helpers: no C library
    # in ring 0 (watcom-check's import step is the authoritative version of this rule).
    ("C library call in core",
     re.compile(r"\b(?:malloc|calloc|realloc|free|memset|memcpy|memmove|memcmp|strlen|strcpy|strncpy|strcmp|"
                r"strncmp|printf|fprintf|sprintf|snprintf|vsnprintf|puts|abort|exit|assert)\s*\("),
     lambda p, top, h: top == "core",
     "core/ runs in the VxD without a C library; use os_malloc/os_memset/os_memcpy/os_log"),
    ("C library header in core",
     re.compile(r"#\s*include\s*<(?:stdlib|string|stdio|assert|math|malloc|memory)\.h>"),
     lambda p, top, h: top == "core",
     "core/ runs in the VxD without a C library"),
    # wcc386 converts float to integer through the clib helper __CHP (probe float_to_int), and
    # FPU use in ring 0 would need the VxD to save the FPU state of the interrupted thread.
    ("floating point in core", re.compile(r"\b(?:float|double)\b"), lambda p, top, h: top == "core",
     "no floating point in core/: Watcom calls clib helpers for it and ring 0 has no saved FPU state"),
    # nv50.drv is compiled in Watcom's default C89 mode, as vmdisp9x does; there, for-loop
    # declarations and 'restrict' fail (probes for_decl, restrict_kw). Applies to the headers
    # the 16-bit driver shares. Mixed declarations and statements also fail there (probe
    # mixed_decl); watcom-check's drv16 step catches those.
    ("C99 declaration in shared header",
     re.compile(r"\bfor\s*\(\s*(?:const\s+)?(?:struct\s+\w+\s*\*?|" + FIXED + r")\s*\**\s*\w+\s*="),
     lambda p, top, h: h and top in ("core", "pushbuf"),
     "for-loop declarations do not compile in nv50.drv's C89 mode; declare the variable first"),
    ("restrict in shared header", re.compile(r"\brestrict\b"),
     lambda p, top, h: h and top in ("core", "pushbuf"),
     "'restrict' does not compile in nv50.drv's C89 mode"),
]

LOCAL_INIT = re.compile(r"^[ \t]+(?:const\s+)?(?:struct\s+\w+|" + FIXED + r")\s+\**\s*\w+\s*(?:\[[^\]]*\])?\s*=\s*\{([^;]*)\}\s*;", re.M)
CONSTANT_TOKEN = re.compile(r"^(?:0[xX][0-9a-fA-F]+[uUlL]*|\d+[uUlL]*|[A-Z_][A-Z0-9_]*)$")
# Parts of an initialiser that are constant whatever identifiers they contain, removed
# before tokenising (all accepted by wcc386 -zastd=c99 and wcc -zW; see test_gen_tools.py).
CONSTANT_PARTS = [
    re.compile(r"\bsizeof\s*\((?:[^()]|\([^()]*\))*\)|\bsizeof\s+\w+"),                 # sizeof
    re.compile(r"\(\s*(?:(?:const|volatile)\s+)*(?:(?:struct|union|enum)\s+\w+|"
               r"(?:" + FIXED + r"\s*)+|\w+_t)\s*(?:\*\s*)*\)"),                             # casts
    re.compile(r"(?:\.\w+|\[[^\]]*\])+\s*=(?!=)"),                                          # designators
    re.compile(r"&\s*\w+"),                                                                 # &object
]


def nonconstant_tokens(init):
    for rx in CONSTANT_PARTS:
        init = rx.sub(" ", init)
    toks = re.findall(r"[A-Za-z_]\w*|0[xX][0-9a-fA-F]+\w*|\d+\w*", init)
    return [t for t in toks if not CONSTANT_TOKEN.match(t)]


def strip(text):
    """Blank out comments and string/char literals, keeping line structure."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(c + " " * (min(j, n) - i - 1) + (c if j < n else ""))
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def scan(p, top):
    text = strip(p.read_text(errors="replace"))
    is_h = p.suffix == ".h"
    found = []
    line = lambda pos: text.count("\n", 0, pos) + 1
    for name, rx, applies, msg in RULES:
        if not applies(p, top, is_h):
            continue
        if rx is None:   # non-constant aggregate initialiser
            for m in LOCAL_INIT.finditer(text):
                if nonconstant_tokens(m.group(1)):
                    found.append(f"{p}:{line(m.start())}: {name}: {msg}")
            continue
        for m in rx.finditer(text):
            found.append(f"{p}:{line(m.start())}: {name}: {msg}")
    return found


def main(dirs):
    findings = []
    for d in dirs:
        top = Path(d).parts[0]
        for p in sorted(Path(d).rglob("*.[ch]")):
            if p.name in SKIP_FILES or SKIP_DIRS & set(p.parts):
                continue
            findings += scan(p, top)
    for f in findings:
        print("portable:", f)
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
