#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
gen_regs.py - generate C headers from the committed envytools rnndb snapshot.

Usage:
    python3 -I core/hw/gen/gen_regs.py core/hw/gen/rnndb core/hw

Input:  core/hw/gen/rnndb/, a partial copy of envytools/rnndb (the files the
        outputs below need, i.e. the transitive closure of their <import>s)
        plus the build-generated nvchipsets.xml. core/hw/gen/rnndb/SNAPSHOT
        names the upstream commit and lists every file with its sha256; the
        generator refuses to run if the parsed set and the listed set differ
        or a file does not match its hash.
Output: core/hw/nv50_defs.h    shared enums, bitsets and in-memory structures
        core/hw/nv50_regs.h    MMIO registers for chipset G92
        core/hw/nv50_2d.h      methods of class 0x502d  (obj-class G80_2D)
        core/hw/nv50_3d.h      methods of class 0x8297  (obj-class G84_3D)
        core/hw/nv50_m2mf.h    methods of class 0x5039  (obj-class G80_M2MF)

The parser is a self-contained re-implementation of the subset of
envytools' rnn.c (rnn_parsefile/rnn_prepdb) and headergen.c that the files
above use: <database>, <import>, <copyright>, <domain>, <reg8/16/32/64>,
<array>, <stripe>, <group>/<use-group>, <bitset>/<bitfield>,
<enum>/<value>, <spectype>, <doc>/<brief> (ignored), and the attributes
rnn.c accepts on them. Variant filtering follows rnn.c prepvarinfo():
"variants" ranges are positions in the active varset enum ("A:B" excludes
B, "A-B" includes it, "A-" runs to the end, ":B" starts at the beginning),
and every constraint on the path from the domain must admit the selected
variant. Unlike headergen, which prints every variant with a variant-name
prefix, this script emits exactly one variant per header and replaces the
variant prefix with a fixed header prefix (see NAMING in the output).

Anything the script does not understand (unknown tag or attribute,
unknown type name, variant name missing from its varset, an element
constrained by a varset that has no selected variant, a selection pattern
that matches nothing, two macros with the same name and different values
other than the rnndb bitfield duplicates listed in KNOWN_DUP_BITFIELDS)
is a hard error.

The output is deterministic: no timestamps, no dependence on dict or
filesystem ordering beyond the documented parse order.
"""
import fnmatch
import hashlib
import re
import sys
from xml.parsers import expat
from pathlib import Path

NS = "{http://nouveau.freedesktop.org/}"

# ---------------------------------------------------------------- configuration

# Root files, parsed in this order into one database. Their imports are
# followed recursively; the closure must equal the SNAPSHOT file list.
ROOT_FILES = [
    "bus/pmc.xml",
    "bus/pbus.xml",
    "bus/ptimer.xml",
    "fifo/g80_pfifo.xml",
    "memory/g80_pfb.xml",
    "graph/g80_pgraph/pgraph.xml",
    "display/g80_pdisplay.xml",
    "graph/g80_2d.xml",
    "graph/g80_3d.xml",
    "graph/nv_m2mf.xml",
    "graph/g80_texture.xml",
]

CHIPSET = "G92"

# One entry per class header. "class" is the obj-class variant the methods
# are filtered for; the class id comes from the obj-class enum value.
CLASS_OUTPUTS = [
    {"file": "nv50_2d.h", "prefix": "NV50_2D", "class": "G80_2D",
     "title": "NV50_2D (class 0x502d) methods"},
    {"file": "nv50_3d.h", "prefix": "NV50_3D", "class": "G84_3D",
     "title": "NV84_3D (class 0x8297, the G84-family 3D class used on G92) methods"},
    {"file": "nv50_m2mf.h", "prefix": "NV50_M2MF", "class": "G80_M2MF",
     "title": "NV50_M2MF (class 0x5039) methods"},
]

# MMIO selection: rnndb paths inside the bare NV_MMIO domain. A pattern
# selects the matching element and everything below it; components are
# matched with fnmatch. Every pattern must match something.
MMIO_SELECT = [
    "PMC",
    "PBUS",
    "PPEEPHOLE",
    "PTIMER",
    "PFB",
    "PFIFO",
    "PFIFO_FLUSH",
    "USER_DMA",
    "PGRAPH",
    "PDISPLAY.INTR_*",
]

# Standalone enums, bitsets and non-MMIO domains emitted into nv50_defs.h in
# addition to every non-inline enum/bitset an emitted element refers to.
DEFS_STANDALONE = [
    "IB_ENTRY",        # bitset, fifo/g80_pfifo.xml: IB (GPFIFO) entry layout
    "G80_RAMFC",       # domain, fifo/g80_pfifo.xml: RAMFC layout
    "G80_QUERY",       # domain, g80_defs.xml: query/semaphore report layout
    "G80_DMAOBJ",      # domain, memory/g80_vm.xml: DMA object layout
    "G80_PDE",         # bitset, memory/g80_vm.xml
    "G80_PTE",         # bitset, memory/g80_vm.xml
    "G80_VM_ENGINE",   # enum, memory/g80_vm.xml
    "G80_VM_CLIENT",   # enum, memory/g80_vm.xml
    "G80_VM_FAULT",    # enum, memory/g80_vm.xml
    "G80_VSTATUS",     # enum, g80_defs.xml (PGRAPH.VSTATUS_* fields)
    "TIC",             # domain, graph/g80_texture.xml: texture image control entry (32 bytes)
    "TSC",             # domain, graph/g80_texture.xml: texture sampler control entry (32 bytes)
]

# Variant sets other than chipset and obj-class, with the variant every
# output selects. graph/g80_texture.xml: TIC.0's COMPONENTS_SIZES depends on
# gk20a_extended_components (USE_COMPONENT_SIZES_EXTENDED, a GK20A-only
# bit); the G92 has no extended format, so NO.
EXTRA_SELECT = {"gk20a_extended_components": "NO"}

# Enums that are variant sets, not value sets. A reference to them by
# type= is not expanded; the selected variant's value is emitted instead.
VARSET_ENUMS = {"chipset", "obj-class"}

# Registers where rnndb gives several alive bitfields the same name. The
# first one (document order) is emitted and the others are listed in a
# comment. Any other macro defined twice with different values is an error.
KNOWN_DUP_BITFIELDS = {
    # memory/g80_pfb.xml: MEM_TIMINGS_0 has two bitfields called RC (7:0 and 31:24).
    ("PFB_MEM_TIMINGS_0", "RC"): "rnndb names both 7:0 and 31:24 RC",
    # fifo/g80_pfifo.xml: CACHE1.ENGINE names all eight 4-bit fields "0"
    # (one per subchannel; field n is bits 4n+3:4n).
    ("PFIFO_CACHE1_ENGINE", "0"): "rnndb names all eight per-subchannel fields 0",
}

VALUE_COL = 56

# ---------------------------------------------------------------- errors


class RnnError(Exception):
    pass


def fail(msg):
    raise RnnError(msg)


# ---------------------------------------------------------------- model


class VarAttrs:
    __slots__ = ("prefix", "varset", "variants")

    def __init__(self):
        self.prefix = None
        self.varset = None
        self.variants = None


class TypeInfo:
    __slots__ = ("name", "shr", "add", "min", "max", "align", "radix", "vals", "bitfields")

    def __init__(self):
        self.name = None
        self.shr = None
        self.add = None
        self.min = None
        self.max = None
        self.align = None
        self.radix = None
        self.vals = []
        self.bitfields = []


class Value:
    __slots__ = ("name", "value", "var", "file", "line")


class Bitfield:
    __slots__ = ("name", "low", "high", "var", "ti", "file", "line")


class Enum:
    __slots__ = ("name", "bare", "inline", "var", "vals", "file")


class Bitset:
    __slots__ = ("name", "bare", "inline", "var", "bitfields", "file")


class Spectype:
    __slots__ = ("name", "ti", "file")


class Group:
    __slots__ = ("name", "subelems")


class Delem:
    __slots__ = ("kind", "name", "offset", "length", "stride", "width", "access",
                 "var", "ti", "subelems", "file", "line")


class Domain:
    __slots__ = ("name", "bare", "width", "size", "var", "subelems", "file")


class Copyright:
    def __init__(self):
        self.firstyear = None
        self.license = None
        self.authors = []    # (name, email, [nicks])


class Database:
    def __init__(self, root):
        self.root = Path(root)
        self.files = []          # relative names in parse order
        self.enums = {}
        self.bitsets = {}
        self.spectypes = {}
        self.groups = {}
        self.domains = {}
        self.copyright = Copyright()


# ---------------------------------------------------------------- XML parsing

class Node:
    """Minimal element tree with line numbers, built with expat."""
    __slots__ = ("tag", "attrib", "children", "text", "tail", "line")

    def __init__(self, tag, attrib, line):
        self.tag, self.attrib, self.children = tag, attrib, []
        self.text, self.tail, self.line = "", "", line

    def __iter__(self):
        return iter(self.children)

    def get(self, key, default=None):
        return self.attrib.get(key, default)


def _parse_xml(path):
    p = expat.ParserCreate(namespace_separator="}")
    stack = []
    top = []

    def start(name, attrs):
        if "}" in name:
            name = "{" + name
        attrs = {(("{" + k) if "}" in k else k): v for k, v in attrs.items()}
        n = Node(name, attrs, p.CurrentLineNumber)
        if stack:
            stack[-1].children.append(n)
        else:
            top.append(n)
        stack.append(n)

    def end(name):
        stack.pop()

    def chars(data):
        if not stack:
            return
        cur = stack[-1]
        if cur.children:
            cur.children[-1].tail += data
        else:
            cur.text += data

    p.StartElementHandler = start
    p.EndElementHandler = end
    p.CharacterDataHandler = chars
    with open(path, "rb") as f:
        try:
            p.Parse(f.read(), True)
        except expat.ExpatError as e:
            fail(f"{path}: XML error: {e}")
    return top[0]


def tag(el):
    t = el.tag
    if t.startswith(NS):
        return t[len(NS):]
    if t.startswith("{"):
        fail(f"unknown XML namespace in tag {t}")
    return t


def where(file, el):
    return f"{file}:{el.line}"


def numattr(file, el, key):
    s = el.get(key)
    try:
        if "x" in s or "X" in s:
            return int(s, 16)
        return int(s, 10)
    except ValueError:
        fail(f"{where(file, el)}: invalid numeric value {s!r} in attribute {key}")


def boolattr(file, el, key):
    s = el.get(key)
    if s in ("yes", "1"):
        return True
    if s in ("no", "0"):
        return False
    fail(f"{where(file, el)}: invalid boolean value {s!r} in attribute {key}")


def check_attrs(file, el, allowed):
    for k in el.attrib:
        if k not in allowed:
            fail(f"{where(file, el)}: unsupported attribute {k!r} on <{tag(el)}>")


TYPE_ATTRS = ("shr", "add", "min", "max", "align", "type", "radix")


def parse_typeattrs(file, el, ti):
    for k in TYPE_ATTRS:
        if k in el.attrib:
            if k == "type":
                ti.name = el.get(k)
            else:
                setattr(ti, k, numattr(file, el, k))


def parse_varattrs(el, va, prefix_ok):
    if prefix_ok and "prefix" in el.attrib:
        va.prefix = el.get("prefix")
    if "varset" in el.attrib:
        va.varset = el.get("varset")
    if "variants" in el.attrib:
        va.variants = el.get("variants")


def is_doc(t):
    return t in ("doc", "brief")


def parse_value(db, file, el):
    check_attrs(file, el, ("name", "value", "varset", "variants"))
    v = Value()
    v.name = el.get("name")
    if v.name is None:
        fail(f"{where(file, el)}: nameless value")
    v.value = numattr(file, el, "value") if "value" in el.attrib else None
    v.var = VarAttrs()
    parse_varattrs(el, v.var, False)
    v.file = file
    v.line = el.line
    for ch in el:
        t = tag(ch)
        if not (try_top(db, file, ch) or is_doc(t)):
            fail(f"{where(file, ch)}: unsupported tag <{t}> in <value>")
    return v


def parse_bitfield(db, file, el):
    check_attrs(file, el, ("name", "high", "low", "pos", "varset", "variants") + TYPE_ATTRS)
    bf = Bitfield()
    bf.name = el.get("name")
    if bf.name is None:
        fail(f"{where(file, el)}: nameless bitfield")
    if "pos" in el.attrib:
        if "low" in el.attrib or "high" in el.attrib:
            fail(f"{where(file, el)}: bitfield has both pos and low/high")
        bf.low = bf.high = numattr(file, el, "pos")
    else:
        if "low" not in el.attrib or "high" not in el.attrib:
            fail(f"{where(file, el)}: bitfield has wrong placement")
        bf.low = numattr(file, el, "low")
        bf.high = numattr(file, el, "high")
    if bf.high < bf.low or bf.high > 63:
        fail(f"{where(file, el)}: bitfield has wrong placement")
    bf.var = VarAttrs()
    parse_varattrs(el, bf.var, False)
    bf.ti = TypeInfo()
    parse_typeattrs(file, el, bf.ti)
    bf.file = file
    bf.line = el.line
    for ch in el:
        if not (try_typetag(db, file, ch, bf.ti) or try_top(db, file, ch) or is_doc(tag(ch))):
            fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <bitfield>")
    return bf


def try_typetag(db, file, el, ti):
    t = tag(el)
    if t == "value":
        ti.vals.append(parse_value(db, file, el))
        return True
    if t == "bitfield":
        ti.bitfields.append(parse_bitfield(db, file, el))
        return True
    return False


def _merge_check(file, el, cur, new, what):
    for k in ("prefix", "varset", "variants"):
        if getattr(cur.var, k) != getattr(new, k):
            fail(f"{where(file, el)}: merge fail for {what} {cur.name}")


def parse_enum(db, file, el):
    check_attrs(file, el, ("name", "bare", "inline", "prefix", "varset", "variants"))
    name = el.get("name")
    if name is None:
        fail(f"{where(file, el)}: nameless enum")
    bare = boolattr(file, el, "bare") if "bare" in el.attrib else False
    inline = boolattr(file, el, "inline") if "inline" in el.attrib else False
    va = VarAttrs()
    parse_varattrs(el, va, True)
    cur = db.enums.get(name)
    if cur:
        _merge_check(file, el, cur, va, "enum")
        if cur.bare != bare or cur.inline != inline:
            fail(f"{where(file, el)}: merge fail for enum {name}")
    else:
        cur = Enum()
        cur.name, cur.bare, cur.inline, cur.var, cur.vals, cur.file = name, bare, inline, va, [], file
        db.enums[name] = cur
    for ch in el:
        t = tag(ch)
        if t == "value":
            cur.vals.append(parse_value(db, file, ch))
        elif not (try_top(db, file, ch) or is_doc(t)):
            fail(f"{where(file, ch)}: unsupported tag <{t}> in <enum>")


def parse_bitset(db, file, el):
    check_attrs(file, el, ("name", "bare", "inline", "prefix", "varset", "variants"))
    name = el.get("name")
    if name is None:
        fail(f"{where(file, el)}: nameless bitset")
    bare = boolattr(file, el, "bare") if "bare" in el.attrib else False
    inline = boolattr(file, el, "inline") if "inline" in el.attrib else False
    va = VarAttrs()
    parse_varattrs(el, va, True)
    cur = db.bitsets.get(name)
    if cur:
        _merge_check(file, el, cur, va, "bitset")
        if cur.bare != bare or cur.inline != inline:
            fail(f"{where(file, el)}: merge fail for bitset {name}")
    else:
        cur = Bitset()
        cur.name, cur.bare, cur.inline, cur.var, cur.bitfields, cur.file = name, bare, inline, va, [], file
        db.bitsets[name] = cur
    for ch in el:
        t = tag(ch)
        if t == "bitfield":
            cur.bitfields.append(parse_bitfield(db, file, ch))
        elif not (try_top(db, file, ch) or is_doc(t)):
            fail(f"{where(file, ch)}: unsupported tag <{t}> in <bitset>")


def parse_spectype(db, file, el):
    check_attrs(file, el, ("name",) + TYPE_ATTRS)
    st = Spectype()
    st.name = el.get("name")
    if st.name is None:
        fail(f"{where(file, el)}: nameless spectype")
    if st.name in db.spectypes:
        fail(f"{where(file, el)}: duplicated spectype name {st.name}")
    st.ti = TypeInfo()
    parse_typeattrs(file, el, st.ti)
    st.file = file
    db.spectypes[st.name] = st
    for ch in el:
        if not (try_typetag(db, file, ch, st.ti) or try_top(db, file, ch) or is_doc(tag(ch))):
            fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <spectype>")


def try_delem(db, file, el):
    t = tag(el)
    if t == "use-group":
        check_attrs(file, el, ("name",))
        d = Delem()
        d.kind, d.name, d.offset, d.length, d.stride, d.width, d.access = "use-group", el.get("name"), 0, 1, 0, 0, "rw"
        if d.name is None:
            fail(f"{where(file, el)}: nameless use-group")
        d.var, d.ti, d.subelems, d.file, d.line = VarAttrs(), TypeInfo(), [], file, el.line
        for ch in el:
            if not is_doc(tag(ch)):
                fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <use-group>")
        return d
    if t in ("array", "stripe"):
        check_attrs(file, el, ("name", "offset", "length", "stride", "prefix", "varset", "variants"))
        d = Delem()
        d.kind = t
        d.name = el.get("name")
        d.offset = numattr(file, el, "offset") if "offset" in el.attrib else 0
        d.length = numattr(file, el, "length") if "length" in el.attrib else 1
        d.stride = numattr(file, el, "stride") if "stride" in el.attrib else 0
        d.width, d.access = 0, "rw"
        d.var = VarAttrs()
        parse_varattrs(el, d.var, True)
        d.ti, d.subelems, d.file, d.line = TypeInfo(), [], file, el.line
        for ch in el:
            sub = try_delem(db, file, ch)
            if sub is not None:
                d.subelems.append(sub)
            elif not (try_top(db, file, ch) or is_doc(tag(ch))):
                fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <{t}>")
        if t == "array" and d.stride == 0:
            fail(f"{where(file, el)}: array {d.name}'s stride is undefined")
        return d
    widths = {"reg8": 8, "reg16": 16, "reg32": 32, "reg64": 64}
    if t not in widths:
        return None
    check_attrs(file, el, ("name", "offset", "length", "stride", "varset", "variants", "access") + TYPE_ATTRS)
    d = Delem()
    d.kind = "reg"
    d.width = widths[t]
    d.name = el.get("name")
    if d.name is None:
        fail(f"{where(file, el)}: nameless register")
    d.offset = numattr(file, el, "offset") if "offset" in el.attrib else 0
    d.length = numattr(file, el, "length") if "length" in el.attrib else 1
    d.stride = numattr(file, el, "stride") if "stride" in el.attrib else 0
    d.access = el.get("access", "rw")
    if d.access not in ("r", "w", "rw"):
        fail(f"{where(file, el)}: wrong access type {d.access!r}")
    d.var = VarAttrs()
    parse_varattrs(el, d.var, False)
    d.ti = TypeInfo()
    parse_typeattrs(file, el, d.ti)
    d.subelems, d.file, d.line = [], file, el.line
    for ch in el:
        if not (try_typetag(db, file, ch, d.ti) or try_top(db, file, ch) or is_doc(tag(ch))):
            fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <{t}>")
    return d


def parse_group(db, file, el):
    check_attrs(file, el, ("name",))
    name = el.get("name")
    if name is None:
        fail(f"{where(file, el)}: nameless group")
    g = db.groups.get(name)
    if g is None:
        g = Group()
        g.name, g.subelems = name, []
        db.groups[name] = g
    for ch in el:
        sub = try_delem(db, file, ch)
        if sub is not None:
            g.subelems.append(sub)
        elif not (try_top(db, file, ch) or is_doc(tag(ch))):
            fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <group>")


def parse_domain(db, file, el):
    check_attrs(file, el, ("name", "bare", "size", "width", "prefix", "varset", "variants"))
    name = el.get("name")
    if name is None:
        fail(f"{where(file, el)}: nameless domain")
    bare = boolattr(file, el, "bare") if "bare" in el.attrib else False
    size = numattr(file, el, "size") if "size" in el.attrib else 0
    width = numattr(file, el, "width") if "width" in el.attrib else 8
    va = VarAttrs()
    parse_varattrs(el, va, True)
    cur = db.domains.get(name)
    if cur:
        _merge_check(file, el, cur, va, "domain")
        if cur.width != width or cur.bare != bare or (size and cur.size and size != cur.size):
            fail(f"{where(file, el)}: merge fail for domain {name}")
        if size:
            cur.size = size
    else:
        cur = Domain()
        cur.name, cur.bare, cur.width, cur.size, cur.var, cur.subelems, cur.file = name, bare, width, size, va, [], file
        db.domains[name] = cur
    for ch in el:
        sub = try_delem(db, file, ch)
        if sub is not None:
            cur.subelems.append(sub)
        elif not (try_top(db, file, ch) or is_doc(tag(ch))):
            fail(f"{where(file, ch)}: unsupported tag <{tag(ch)}> in <domain>")


def _content(el):
    # rnn.c getcontent(): direct text children only, leading/trailing space stripped
    parts = [el.text or ""] + [(c.tail or "") for c in el]
    return "".join(parts).strip()


def parse_copyright(db, file, el):
    check_attrs(file, el, ("year",))
    cr = db.copyright
    if "year" in el.attrib:
        y = numattr(file, el, "year")
        if cr.firstyear is None or y < cr.firstyear:
            cr.firstyear = y
    for ch in el:
        t = tag(ch)
        if t == "license":
            check_attrs(file, ch, ())
            text = _content(ch)
            if cr.license is not None and cr.license != text:
                fail(f"{where(file, ch)}: multiple different licenses")
            cr.license = text
        elif t == "author":
            check_attrs(file, ch, ("name", "email"))
            nicks = []
            for n in ch:
                if tag(n) != "nick":
                    fail(f"{where(file, n)}: unsupported tag <{tag(n)}> in <author>")
                check_attrs(file, n, ("name",))
                if n.get("name") is None:
                    fail(f"{where(file, n)}: missing name attribute for nick")
                nicks.append(n.get("name"))
            cr.authors.append((ch.get("name"), ch.get("email"), nicks))
        else:
            fail(f"{where(file, ch)}: unsupported tag <{t}> in <copyright>")


def try_top(db, file, el):
    t = tag(el)
    if t == "enum":
        parse_enum(db, file, el)
    elif t == "bitset":
        parse_bitset(db, file, el)
    elif t == "group":
        parse_group(db, file, el)
    elif t == "domain":
        parse_domain(db, file, el)
    elif t == "spectype":
        parse_spectype(db, file, el)
    elif t == "import":
        check_attrs(file, el, ("file",))
        sub = el.get("file")
        if sub is None:
            fail(f"{where(file, el)}: missing file attribute for import")
        parse_file(db, sub)
    elif t == "copyright":
        parse_copyright(db, file, el)
    else:
        return False
    return True


def parse_file(db, name):
    if name in db.files:
        return
    path = db.root / name
    if not path.is_file():
        fail(f"{name}: not in the rnndb snapshot ({db.root}); add it to the snapshot and SNAPSHOT")
    db.files.append(name)
    root = _parse_xml(path)
    if tag(root) != "database":
        fail(f"{name}: wrong top-level tag <{tag(root)}>")
    for k in root.attrib:
        if not k.startswith("{http://www.w3.org/2001/XMLSchema-instance}"):
            fail(f"{name}: unsupported attribute {k!r} on <database>")
    for ch in root:
        if not (try_top(db, name, ch) or is_doc(tag(ch))):
            fail(f"{where(name, ch)}: unsupported tag <{tag(ch)}> in <database>")


# ---------------------------------------------------------------- variants


class VCtx:
    """Prepared variant context (rnn.c struct rnnvarinfo after prepvarinfo)."""
    __slots__ = ("prefenum", "varset", "varsets", "dead")


def find_enum(db, name, what):
    en = db.enums.get(name)
    if en is None:
        fail(f"{what}: unknown enum {name!r} used as prefix/varset")
    return en


def parse_variants(en, s, what):
    names = [v.name for v in en.vals]
    n = len(names)

    def idx(nm):
        if nm not in names:
            fail(f"{what}: cannot find variant {nm!r} in enum {en.name}")
        return names.index(nm)

    out = set()
    i = 0
    while True:
        while i < len(s) and s[i] == " ":
            i += 1
        if i >= len(s):
            break
        j = i
        while j < len(s) and s[j] not in ":- ":
            j += 1
        first = s[i:j]
        if j >= len(s) or s[j] == " ":
            out.add(idx(first))
            i = j
        else:
            k = j + 1
            while k < len(s) and s[k] != " ":
                k += 1
            second = s[j + 1:k]
            a = idx(first) if first else 0
            b = n
            if second:
                b = idx(second)
                if s[j] == "-":
                    b += 1
            out.update(range(a, b))
            i = k
    return out


def prep(db, va, parent, what):
    c = VCtx()
    c.prefenum = parent.prefenum if parent else None
    if va.prefix is not None:
        c.prefenum = None if va.prefix == "none" else find_enum(db, va.prefix, what)
    c.varsets = dict(parent.varsets) if parent else {}
    varsetname = va.varset
    if c.prefenum is None and varsetname is None and parent is not None:
        varsetname = parent.varset
    c.varset = varsetname
    active = c.prefenum
    if varsetname is not None:
        active = find_enum(db, varsetname, what)
    c.dead = parent.dead if parent else False
    if va.variants is not None:
        if active is None:
            fail(f"{what}: variants={va.variants!r} without an active varset")
        allowed = c.varsets.get(active.name, frozenset(range(len(active.vals))))
        allowed = frozenset(allowed & parse_variants(active, va.variants, what))
        c.varsets[active.name] = allowed
        if not allowed:
            c.dead = True
    return c


class Selection:
    def __init__(self, db, variants):
        self.db = db
        self.variants = dict(variants)
        self.index = {}
        for ename, vname in variants.items():
            en = find_enum(db, ename, "selection")
            names = [v.name for v in en.vals]
            if vname not in names:
                fail(f"selection: {vname!r} is not a value of enum {ename}")
            self.index[ename] = names.index(vname)

    def alive(self, c, what):
        if c.dead:
            return False
        for ename, allowed in sorted(c.varsets.items()):
            if ename not in self.index:
                fail(f"{what}: constrained by varset {ename!r}, which has no selected variant here")
            if self.index[ename] not in allowed:
                return False
        return True


# ---------------------------------------------------------------- types

BUILTIN_TYPES = {"hex", "float", "uint", "int", "boolean", "fixed", "ufixed", "bitfield", "enum"}


class RType:
    __slots__ = ("kind", "ref", "vals", "bitfields")


def resolve_type(db, ti, width, what):
    r = RType()
    r.ref = None
    r.vals = list(ti.vals)
    r.bitfields = list(ti.bitfields)
    if ti.name is not None:
        en = db.enums.get(ti.name)
        bs = db.bitsets.get(ti.name)
        st = db.spectypes.get(ti.name)
        if en is not None:
            if en.inline:
                r.kind = "inline_enum"
                r.vals += en.vals
            else:
                r.kind, r.ref = "enum", en
        elif bs is not None:
            if bs.inline:
                r.kind = "inline_bitset"
                r.bitfields += bs.bitfields
            else:
                r.kind, r.ref = "bitset", bs
        elif st is not None:
            r.kind, r.ref = "spectype", st
        elif ti.name in BUILTIN_TYPES:
            r.kind = {"bitfield": "inline_bitset", "enum": "inline_enum"}.get(ti.name, ti.name)
        else:
            fail(f"{what}: unknown type {ti.name!r}")
    elif ti.bitfields:
        r.kind = "inline_bitset"
    elif ti.vals:
        r.kind = "inline_enum"
    elif width == 1:
        r.kind = "boolean"
    else:
        r.kind = "hex"
    return r


# ---------------------------------------------------------------- emission

IDENT = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def cat(a, b):
    return b if a is None else f"{a}_{b}"


def hexval(v):
    if v < 0 or v >= 1 << 64:
        fail(f"value {v:#x} does not fit in 64 bits")
    if v > 0xffffffff:
        return f"0x{v:016x}ULL"
    return f"0x{v:08x}"


class Out:
    """One generated header: an ordered list of lines plus its macro table."""

    def __init__(self, name, prefix, names):
        self.name = name
        self.prefix = prefix
        self.long_index = prefix == "NV"   # MMIO/defs: indexed macros use UL constants
        self.lines = []
        self.names = names          # shared across all outputs: macro -> (value text, origin)
        self.files = set()
        self.refs = []              # non-inline enums/bitsets referenced, in order
        self.manifest = []          # emitted registers, for tools/gen/check_headers.py

    def blank(self):
        if self.lines and self.lines[-1] != "":
            self.lines.append("")

    def comment(self, text):
        self.lines.append(f"/* {text} */")

    def define(self, fullname, value, origin, comment=None, params=None):
        macro = f"{self.prefix}_{fullname}"
        if not IDENT.match(macro):
            fail(f"{origin}: {macro!r} is not a valid C identifier")
        prev = self.names.get(macro)
        if prev is not None:
            if prev[0] == value:
                return
            fail(f"{origin}: macro {macro} redefined as {value} (first {prev[0]} at {prev[1]})")
        self.names[macro] = (value, origin)
        head = f"#define {macro}" + (f"({params})" if params else "")
        pad = VALUE_COL - len(head)
        line = head + (" " * pad if pad > 0 else " ") + value
        if comment:
            line += f"  /* {comment} */"
        self.lines.append(line)


class Emitter:
    def __init__(self, db, sel, out):
        self.db = db
        self.sel = sel
        self.out = out
        self.cur = None             # manifest entry whose top-level fields are being emitted

    # -- types

    def ref_comment(self, r):
        if r.kind == "enum" and r.ref.name in VARSET_ENUMS:
            return f"{r.ref.name} id, see NV_{r.ref.name.upper().replace('-', '_')}_{self.sel.variants.get(r.ref.name, '?')}"
        if r.kind in ("enum", "bitset"):
            if r.ref.name not in self.out.refs:
                self.out.refs.append(r.ref.name)
            return f"{r.kind} {r.ref.name}: NV_{cat(None if r.ref.bare else r.ref.name, '*')} in nv50_defs.h"
        return None

    def typeinfo(self, ti, r, fullname, shift, ctx, origin):
        o = self.out
        if ti.shr:
            o.define(f"{fullname}__SHR", str(ti.shr), origin)
        if ti.min is not None:
            o.define(f"{fullname}__MIN", hexval(ti.min), origin)
        if ti.max is not None:
            o.define(f"{fullname}__MAX", hexval(ti.max), origin)
        if ti.align is not None:
            o.define(f"{fullname}__ALIGN", hexval(ti.align), origin)
        if ti.radix is not None:
            o.define(f"{fullname}__RADIX", hexval(ti.radix), origin)
        for v in r.vals:
            self.value(v, fullname, shift, ctx)
        seen = set()
        for bf in r.bitfields:
            bc = prep(self.db, bf.var, ctx, origin)
            if not self.sel.alive(bc, origin):
                continue
            if bf.name in seen:
                key = (fullname, bf.name)
                if key not in KNOWN_DUP_BITFIELDS:
                    fail(f"{origin}: two alive bitfields named {bf.name}")
                self.out.comment(f"{fullname}_{bf.name} also at bits {bf.high}:{bf.low} "
                                 f"({KNOWN_DUP_BITFIELDS[key]}); not emitted")
                continue
            seen.add(bf.name)
            self.bitfield(bf, fullname, shift, ctx)

    def value(self, v, prefix, shift, parent):
        name = cat(prefix, v.name)
        what = f"{v.file}:{v.line} value {name}"
        c = prep(self.db, v.var, parent, what)
        if not self.sel.alive(c, what):
            return
        if v.value is None:
            return
        self.out.files.add(v.file)
        self.out.define(name, hexval(v.value << shift), what)

    def bitfield(self, bf, prefix, shift, parent):
        name = cat(prefix, bf.name)
        what = f"{bf.file}:{bf.line} bitfield {name}"
        c = prep(self.db, bf.var, parent, what)
        if not self.sel.alive(c, what):
            return
        self.out.files.add(bf.file)
        mask = ((1 << (bf.high + 1)) - (1 << bf.low)) << shift
        if mask >= 1 << 64:
            fail(f"{what}: field does not fit in 64 bits after shifting by {shift}")
        r = resolve_type(self.db, bf.ti, bf.high - bf.low + 1, what)
        rc = self.ref_comment(r)
        if self.cur is not None and shift == 0 and prefix == self.cur["fullname"]:
            self.cur["fields"].append({"name": bf.name, "low": bf.low, "high": bf.high,
                                       "kind": r.kind, "macro": f"{self.out.prefix}_{name}"})
        if r.kind == "boolean":
            self.out.define(name, hexval(mask), what, rc)
        else:
            self.out.define(f"{name}__MASK", hexval(mask), what, rc)
            self.out.define(f"{name}__SHIFT", str(bf.low + shift), what)
        self.typeinfo(bf.ti, r, name, bf.low + shift, c, what)

    # -- elements

    def delem(self, e, offset, strides, prefix, parent, domwidth, state, path=(), lens=()):
        """state: None = everything selected, else a list of pattern suffixes still to match."""
        if e.kind == "use-group":
            g = self.db.groups.get(e.name)
            if g is None:
                fail(f"{e.file}:{e.line}: group {e.name} not found")
            sub = Delem()
            sub.kind, sub.name, sub.offset, sub.length, sub.stride = "stripe", None, 0, 1, 0
            sub.width, sub.access, sub.var, sub.ti = 0, "rw", e.var, TypeInfo()
            sub.subelems, sub.file, sub.line = g.subelems, e.file, e.line
            e = sub
        fullname = cat(prefix, e.name) if e.name else prefix
        what = f"{e.file}:{e.line} {e.kind} {fullname}"
        c = prep(self.db, e.var, parent, what)
        if not self.sel.alive(c, what):
            return
        stride = e.stride
        if e.length != 1 and not stride:
            if e.kind != "reg":
                fail(f"{what}: length {e.length} but no stride")
            stride = e.width // domwidth
        # selection
        selected = state is None
        child_state = state
        if state is not None and e.name is not None:
            child_state = []
            for pat, rest in state:
                if fnmatch.fnmatchcase(e.name, rest[0]):
                    if len(rest) == 1:
                        pat[1] += 1
                        selected = True
                    else:
                        child_state.append((pat, rest[1:]))
            if selected:
                child_state = None
            elif not child_state:
                return
        elif state is not None and e.name is None:
            selected = False
        my_strides = strides + [stride] if e.length != 1 else strides
        my_lens = lens + (e.length,) if e.length != 1 else lens
        my_path = path
        if e.name is not None:
            my_path = path + ((e.name, e.length != 1),)
        elif e.length != 1:
            my_path = path + ((None, True),)
        if e.name is not None and selected:
            o = self.out
            o.files.add(e.file)
            r = resolve_type(self.db, e.ti, e.width, what)
            notes = []
            if e.kind == "reg" and e.access != "rw":
                notes.append({"r": "read-only", "w": "write-only"}[e.access])
            rc = self.ref_comment(r)
            if rc:
                notes.append(rc)
            note = "; ".join(notes) if notes else None
            if my_strides:
                params = ", ".join(f"i{i}" for i in range(len(my_strides)))
                # 16-bit int safety: MMIO offsets need 32 bits, so their
                # base and strides are unsigned long; method offsets stay
                # int, which is only safe while the largest index fits.
                top = offset + e.offset + sum(st * (n - 1) for st, n in zip(my_strides, my_lens))
                suf = "UL" if o.long_index else ""
                if not o.long_index and top > 0x7fff:
                    fail(f"{what}: indexed macro reaches {top:#x}, beyond a 16-bit int")
                expr = f"0x{offset + e.offset:08x}{suf}" + "".join(
                    f" + 0x{st:x}{suf}*(i{i})" for i, st in enumerate(my_strides))
                o.define(fullname, f"({expr})", what, note, params)
            else:
                o.define(fullname, hexval(offset + e.offset), what, note)
            if stride:
                o.define(f"{fullname}__ESIZE", hexval(stride), what)
            if e.length != 1:
                o.define(f"{fullname}__LEN", hexval(e.length), what)
            self.cur = {"fullname": fullname, "macro": f"{o.prefix}_{fullname}", "kind": e.kind,
                        "path": my_path, "offset": offset + e.offset, "strides": list(my_strides),
                        "lens": list(my_lens), "width": e.width, "access": e.access,
                        "file": e.file, "fields": []}
            o.manifest.append(self.cur)
            if r.kind == "bitset":
                bc = prep(self.db, r.ref.var, None, what)
                self.cur["ref"] = (f"NV_{cat(None if r.ref.bare else r.ref.name, '')}",
                                   [bf.name for bf in r.ref.bitfields
                                    if self.sel.alive(prep(self.db, bf.var, bc, what), what)])
            self.typeinfo(e.ti, r, fullname, 0, c, what)
            self.cur = None
            o.blank()
        elif e.kind == "reg" and e.name is not None:
            return
        for sub in e.subelems:
            self.delem(sub, offset + e.offset, my_strides, fullname, c, domwidth,
                       child_state if e.name is not None else (None if selected else child_state),
                       my_path, my_lens)

    def domain(self, dom, patterns):
        c = prep(self.db, dom.var, None, f"domain {dom.name}")
        if not self.sel.alive(c, f"domain {dom.name}"):
            fail(f"domain {dom.name} is dead for the selected variant")
        prefix = None if dom.bare else dom.name
        state = None
        if patterns is not None:
            state = [([p, 0], p.split(".")) for p in patterns]
        if prefix is not None and dom.size:
            self.out.define(f"{prefix}__SIZE", hexval(dom.size), f"domain {dom.name}")
        for e in dom.subelems:
            self.delem(e, 0, [], prefix, c, dom.width, state)
        if state is not None:
            for pat, _ in state:
                if pat[1] == 0:
                    fail(f"selection pattern {pat[0]!r} matched nothing in domain {dom.name}")

    def enum(self, en):
        c = prep(self.db, en.var, None, f"enum {en.name}")
        if not self.sel.alive(c, f"enum {en.name}"):
            fail(f"enum {en.name} is dead for the selected variant")
        self.out.files.add(en.file)
        self.out.comment(f"enum {en.name} ({en.file})")
        for v in en.vals:
            self.value(v, None if en.bare else en.name, 0, c)
        self.out.blank()

    def bitset(self, bs):
        c = prep(self.db, bs.var, None, f"bitset {bs.name}")
        if not self.sel.alive(c, f"bitset {bs.name}"):
            fail(f"bitset {bs.name} is dead for the selected variant")
        self.out.files.add(bs.file)
        self.out.comment(f"bitset {bs.name} ({bs.file})")
        for bf in bs.bitfields:
            self.bitfield(bf, None if bs.bare else bs.name, 0, c)
        self.out.blank()


# ---------------------------------------------------------------- validation


def validate(db):
    """Prepare everything in the database once (variants, types, groups),
    so that a malformed construct anywhere in the snapshot is an error even
    if no output uses it. Mirrors rnn_prepdb()."""

    def ti_check(ti, width, ctx, what):
        r = resolve_type(db, ti, width, what)
        for v in r.vals:
            prep(db, v.var, ctx, f"{what} value {v.name}")
        for bf in r.bitfields:
            bc = prep(db, bf.var, ctx, f"{what} bitfield {bf.name}")
            if not bc.dead:
                ti_check(bf.ti, bf.high - bf.low + 1, bc, f"{what}.{bf.name}")

    def delem_check(e, ctx, domwidth, what):
        subs = e.subelems
        if e.kind == "use-group":
            g = db.groups.get(e.name)
            if g is None:
                fail(f"{e.file}:{e.line}: group {e.name} not found")
            subs = g.subelems
        name = f"{what}.{e.name}" if e.name else what
        c = prep(db, e.var, ctx, f"{e.file}:{e.line} {name}")
        if c.dead:
            return
        if e.length != 1 and not e.stride and e.kind != "reg":
            fail(f"{e.file}:{e.line}: {name} has length {e.length} but no stride")
        if e.kind == "reg":
            ti_check(e.ti, e.width, c, f"{e.file}:{e.line} {name}")
        for s in subs:
            delem_check(s, c, domwidth, name)

    for en in db.enums.values():
        c = prep(db, en.var, None, f"enum {en.name}")
        if not en.inline:
            for v in en.vals:
                prep(db, v.var, c, f"enum {en.name} value {v.name}")
    for bs in db.bitsets.values():
        c = prep(db, bs.var, None, f"bitset {bs.name}")
        if not bs.inline:
            for bf in bs.bitfields:
                bc = prep(db, bf.var, c, f"bitset {bs.name} bitfield {bf.name}")
                if not bc.dead:
                    ti_check(bf.ti, bf.high - bf.low + 1, bc, f"bitset {bs.name}.{bf.name}")
    for dom in db.domains.values():
        c = prep(db, dom.var, None, f"domain {dom.name}")
        for e in dom.subelems:
            delem_check(e, c, dom.width, dom.name)
    for st in db.spectypes.values():
        resolve_type(db, st.ti, 32, f"spectype {st.name}")


# ---------------------------------------------------------------- snapshot


def read_snapshot(root):
    p = Path(root) / "SNAPSHOT"
    if not p.is_file():
        fail(f"{p} missing")
    commit = None
    files = {}
    for ln in p.read_text().splitlines():
        s = ln.strip()
        if not s or s.startswith("#"):
            continue
        if s.startswith("envytools-commit "):
            commit = s.split()[1]
            continue
        if s.startswith("upstream "):
            continue
        parts = s.split()
        if len(parts) != 2 or not re.match(r"^[0-9a-f]{64}$", parts[0]):
            fail(f"{p}: cannot parse line {ln!r}")
        files[parts[1]] = parts[0]
    if commit is None or not re.match(r"^[0-9a-f]{40}$", commit):
        fail(f"{p}: no envytools-commit line with a full hash")
    return commit, files


def check_snapshot(db, listed):
    parsed = set(db.files)
    xml_listed = {f for f in listed if f.endswith(".xml")}
    if parsed != xml_listed:
        missing = sorted(parsed - xml_listed)
        extra = sorted(xml_listed - parsed)
        fail(f"SNAPSHOT file list does not match the import closure: "
             f"not listed {missing}, listed but unused {extra}")
    for f, h in sorted(listed.items()):
        data = (db.root / f).read_bytes()
        if hashlib.sha256(data).hexdigest() != h:
            fail(f"{f}: sha256 does not match SNAPSHOT (snapshot files are verbatim upstream copies)")


# ---------------------------------------------------------------- headers

NAMING_COMMON = """\
Naming: every macro is <P>_<rnndb full name>, <P> being this header's
prefix (here: {prefix}). The rnndb full name is the path of element names
from the domain down joined with '_'; rnndb's own variant prefix (G80_,
G84_3D_, ...) is dropped because each header holds exactly one variant.
  <P>_<REG>                  offset of a register or method
  <P>_<REG>(i0, ...)         offset of an indexed one; <P>_<REG>__ESIZE is
                             the stride, <P>_<REG>__LEN the element count
  <P>_<REG>_<FIELD>__MASK    bitfield mask, in register position
  <P>_<REG>_<FIELD>__SHIFT   bitfield low bit
  <P>_<REG>_<FIELD>          single-bit boolean field: its mask
  <P>_<REG>_<FIELD>_<VALUE>  enum value, already shifted into position
  ..__SHR                    the field holds (value >> SHR)
  ..__MIN/__MAX/__ALIGN      limits recorded in rnndb
Values of a shared rnndb enum or bitset (one defined once and referenced
by many registers) are in nv50_defs.h; the comment on the field names it.
16-bit code: indexed MMIO macros (prefix NV) use unsigned long constants
(0x...UL), so they do not overflow a 16-bit int; indexed class-method
macros stay plain int, and gen_regs.py fails if one could exceed 0x7fff."""


def header_text(out, title, commit, db, extra_doc, includes, body_lines):
    guard = re.sub(r"[^A-Za-z0-9]", "_", out.name).upper()
    files = [f for f in db.files if f in out.files]
    cr = db.copyright
    lines = []
    lines.append("/*")
    lines.append(f" * {out.name} - {title}")
    lines.append(" *")
    lines.append(" * GENERATED FILE, DO NOT EDIT.")
    lines.append(" * Generator: core/hw/gen/gen_regs.py (run `make gen`; `make test` fails if stale)")
    lines.append(" * Input:     core/hw/gen/rnndb, envytools rnndb snapshot at commit")
    lines.append(f" *            {commit}")
    for ln in extra_doc.splitlines():
        lines.append(" *" + (" " + ln if ln else ""))
    lines.append(" *")
    for ln in NAMING_COMMON.format(prefix=out.prefix).splitlines():
        lines.append(" * " + ln if ln else " *")
    lines.append(" *")
    lines.append(" * rnndb files contributing to this header:")
    for f in files:
        lines.append(f" *   {f}")
    lines.append(" *")
    lines.append(f" * The rnndb these definitions come from is Copyright (C) {cr.firstyear} and later")
    lines.append(" * by the following authors (rnndb copyright.xml):")
    for name, email, nicks in cr.authors:
        s = name or ""
        if email:
            s += f" <{email}>"
        if nicks:
            s += " (" + ", ".join(nicks) + ")"
        lines.append(f" *   {s}")
    lines.append(" *")
    for ln in (cr.license or "").splitlines():
        ln = ln.rstrip()
        lines.append(" * " + ln if ln else " *")
    lines.append(" */")
    lines.append(f"#ifndef {guard}")
    lines.append(f"#define {guard}")
    lines.append("")
    for inc in includes:
        lines.append(f'#include "{inc}"')
    if includes:
        lines.append("")
    body = list(body_lines)
    while body and body[-1] == "":
        body.pop()
    lines += body
    lines.append("")
    lines.append(f"#endif /* {guard} */")
    for ln in lines:
        if "//" in ln and not ln.lstrip().startswith(("*", "/*")):
            fail(f"{out.name}: generated line contains '//': {ln}")
    return "\n".join(lines) + "\n"


def generate(rnndb, outdir, write=True):
    """Parse the snapshot and build every header. Returns ({name: text},
    {name: Out}); writes the files into outdir unless write is False."""
    rnndb = Path(rnndb)
    outdir = Path(outdir) if outdir is not None else None
    commit, listed = read_snapshot(rnndb)
    db = Database(rnndb)
    for f in ROOT_FILES:
        parse_file(db, f)
    check_snapshot(db, listed)
    validate(db)

    names = {}
    results = {}
    chipsel = Selection(db, dict({"chipset": CHIPSET}, **EXTRA_SELECT))
    chip_enum = db.enums["chipset"]
    chip_val = [v for v in chip_enum.vals if v.name == CHIPSET][0]

    # ---- MMIO
    regs = Out("nv50_regs.h", "NV", names)
    regs.lines.append(f"/* Chipset these registers were filtered for ({chip_enum.file}). */")
    regs.define(f"CHIPSET_{CHIPSET}", hexval(chip_val.value), f"enum chipset value {CHIPSET}")
    regs.files.add(chip_enum.file)
    regs.blank()
    Emitter(db, chipsel, regs).domain(db.domains["NV_MMIO"], MMIO_SELECT)
    results["nv50_regs.h"] = (regs, "G92 MMIO registers (BAR0 byte offsets)",
                              "Variant:   chipset " + CHIPSET + "\nSelection: "
                              + ", ".join(MMIO_SELECT) + " (rnndb NV_MMIO paths)")

    # ---- classes
    objclass = db.enums["obj-class"]
    for co in CLASS_OUTPUTS:
        sel = Selection(db, dict({"chipset": CHIPSET, "obj-class": co["class"]}, **EXTRA_SELECT))
        cv = [v for v in objclass.vals if v.name == co["class"]][0]
        cvc = prep(db, cv.var, prep(db, objclass.var, None, "obj-class"), f"obj-class {cv.name}")
        if not chipsel.alive(cvc, f"obj-class {cv.name}"):
            fail(f"class {co['class']} does not exist on chipset {CHIPSET} according to rnndb")
        o = Out(co["file"], co["prefix"], names)
        o.lines.append(f"/* Class id of obj-class {co['class']} ({objclass.file}); the methods below")
        o.lines.append(f" * are the ones rnndb lists for that class on chipset {CHIPSET}. */")
        o.define("CLASS", hexval(cv.value), f"enum obj-class value {cv.name}")
        o.files.add(objclass.file)
        o.blank()
        Emitter(db, sel, o).domain(db.domains["SUBCHAN"], None)
        results[co["file"]] = (o, co["title"],
                               f"Variant:   chipset {CHIPSET}, obj-class {co['class']}\n"
                               "Offsets are method addresses (byte offsets within a subchannel).")

    # ---- shared definitions: whitelist plus everything referenced, to closure
    defs = Out("nv50_defs.h", "NV", names)
    em = Emitter(db, chipsel, defs)
    queue = list(DEFS_STANDALONE)
    for name in ["nv50_regs.h"] + [c["file"] for c in CLASS_OUTPUTS]:
        for r in results[name][0].refs:
            if r not in queue:
                queue.append(r)
    done = set()
    while queue:
        name = queue.pop(0)
        if name in done:
            continue
        done.add(name)
        if name in db.domains:
            dom = db.domains[name]
            if dom.bare:
                fail(f"standalone domain {name} is bare")
            defs.comment(f"domain {name} ({dom.file})")
            defs.files.add(dom.file)
            em.domain(dom, None)
        elif name in db.bitsets and not db.bitsets[name].inline:
            em.bitset(db.bitsets[name])
        elif name in db.enums and not db.enums[name].inline:
            if name in VARSET_ENUMS:
                fail(f"varset enum {name} requested in nv50_defs.h")
            em.enum(db.enums[name])
        else:
            fail(f"standalone item {name!r} is not a domain, non-inline bitset or non-inline enum")
        for r in defs.refs:
            if r not in done and r not in queue:
                queue.append(r)
    results["nv50_defs.h"] = (defs, "shared G80-family enums, bitsets and in-memory structures",
                              f"Variant:   chipset {CHIPSET}\n"
                              "Contents:  " + ", ".join(DEFS_STANDALONE)
                              + ",\n           plus every shared enum/bitset the other generated headers name.")

    order = ["nv50_defs.h", "nv50_regs.h"] + [c["file"] for c in CLASS_OUTPUTS]
    texts = {}
    for name in order:
        o, title, doc = results[name]
        incs = [] if name == "nv50_defs.h" else ["hw/nv50_defs.h"]
        texts[name] = header_text(o, title, commit, db, doc, incs, o.lines)
    if write:
        outdir.mkdir(parents=True, exist_ok=True)
        for name in order:
            (outdir / name).write_text(texts[name])
    return texts, {name: results[name][0] for name in order}


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    try:
        texts, _ = generate(argv[1], argv[2])
    except RnnError as e:
        print(f"gen_regs.py: error: {e}", file=sys.stderr)
        return 1
    for name, t in texts.items():
        print(f"gen_regs.py: {argv[2]}/{name}: {t.count(chr(10) + '#define')} macros")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
