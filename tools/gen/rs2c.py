#!/usr/bin/env python3
"""rs2c.py - turn windows-rs generated Rust bindings into a C header with the
same structure layouts (i686, MS layout), constants and GUIDs, so that
`make ddi-check` can compare hal32/ddi with Microsoft's own declarations.

Part of nvlegacy (MIT license). Adapted from the scratch tool of the
independent review of hal32/ddi (2026-10). Input: the windows-rs 0.58.0
files fetched by tools/gen/fetch-refs.sh into ref/windows-rs; output only
goes to build/, never into the tree (a build never needs ref/).

Usage: rs2c.py IN.rs [IN.rs ...] OUT.h

Only layout matters: pointers/handles/function pointers become void *,
enums and newtype enums become integer typedefs. Anonymous members
(AnonymousN of type X_N) are emitted as unnamed unions/structs so the DDK
member names work in offsetof. Packed structs (#[repr(C, packed(n))])
keep their packing.
"""
import re, sys

SCALARS = {"u8": "unsigned char", "i8": "signed char", "u16": "unsigned short",
           "i16": "short", "u32": "unsigned int", "i32": "int",
           "u64": "unsigned long long", "i64": "long long", "f32": "float",
           "f64": "double", "usize": "unsigned int", "isize": "int",
           "bool": "unsigned char"}

# external names -> C (windows.h provides these)
EXTERNAL = {
    "RECT": "RECT", "RECTL": "RECTL", "POINT": "POINT", "POINTL": "POINTL",
    "BOOL": "BOOL", "BOOLEAN": "BOOLEAN", "HANDLE": "void *", "LUID": "LUID",
    "HWND": "void *", "HDC": "void *", "HPALETTE": "void *", "HINSTANCE": "void *",
    "HMODULE": "void *", "HRESULT": "HRESULT", "GUID": "GUID", "SIZE": "SIZE",
    "LARGE_INTEGER": "LARGE_INTEGER", "PALETTEENTRY": "PALETTEENTRY",
    "Matrix4x4": "rs_Matrix4x4", "HRGN": "void *", "HBITMAP": "void *",
    "LPARAM": "LPARAM", "WPARAM": "WPARAM", "NTSTATUS": "LONG", "HMONITOR": "void *",
    "FILETIME": "FILETIME", "IUnknown": "void *", "IUnknown_Vtbl": "void *",
    "PSTR": "void *", "PCSTR": "void *", "PWSTR": "void *", "PCWSTR": "void *",
    "LPDDGAMMACALIBRATORPROC": "void *",
}


def parse(files):
    structs = {}   # name -> (kind, packed, [(fname, ftype)])
    types = {}     # name -> rust type string (pub type)
    consts = []    # (name, typ, value)
    order = []
    for fn in files:
        lines = open(fn).read().split("\n")
        i = 0
        packed = False
        while i < len(lines):
            ln = lines[i]
            if ln.startswith("#[repr(C, packed"):
                packed = True
            elif ln.startswith("#[repr(C)]"):
                packed = False
            m = re.match(r"pub (struct|union) (\w+) \{$", ln)
            if m:
                kind, name = m.group(1), m.group(2)
                fields = []
                i += 1
                while not lines[i].startswith("}"):
                    fm = re.match(r"\s*pub (r#)?(\w+): (.*),$", lines[i])
                    if fm:
                        fields.append((fm.group(2), fm.group(3)))
                    i += 1
                if name not in structs:
                    structs[name] = (kind, packed, fields)
                    order.append(name)
                packed = False
                i += 1
                continue
            m = re.match(r"pub struct (\w+)\(pub (\w+)\);", ln)
            if m:
                types.setdefault(m.group(1), m.group(2))
            m = re.match(r"pub type (\w+) = (.*);", ln)
            if m:
                types.setdefault(m.group(1), m.group(2))
            m = re.match(r"pub const (\w+): (.*?) = (.*);$", ln)
            if m:
                consts.append((m.group(1), m.group(2), m.group(3)))
            i += 1
    return structs, types, consts, order


def base(name):
    return name.split("::")[-1]


class Tr:
    def __init__(self, structs, types):
        self.structs, self.types = structs, types

    def ctype(self, rt, fname):
        """return (ctype_prefix, suffix) for a rust type."""
        rt = rt.strip()
        if rt in SCALARS:
            return SCALARS[rt], ""
        if rt.startswith("*mut") or rt.startswith("*const"):
            return "void *", ""
        if rt.startswith("Option<") or rt.startswith("unsafe extern") or rt.startswith("core::mem::ManuallyDrop"):
            return "void *", ""
        m = re.match(r"\[(.*); (\d+)\]$", rt)
        if m:
            inner, n = self.ctype(m.group(1), fname)
            return inner, "[%s]%s" % (m.group(2), n)
        if rt == "core::ffi::c_void":
            return "void", ""
        b = base(rt)
        if b in self.structs:
            return b, ""
        if b in self.types:
            return b, ""
        if b in EXTERNAL:
            return EXTERNAL[b], ""
        raise KeyError("unknown type %s (field %s)" % (rt, fname))

    def deps(self, name, acc):
        kind, packed, fields = self.structs[name]
        for fnm, ft in fields:
            if (ft.startswith("*") or ft.startswith("Option<") or ft.startswith("core::mem")
                    or ft.startswith("unsafe extern")):
                continue
            b = base(re.sub(r"^\[(.*); \d+\]$", r"\1", ft.strip()))
            b = base(re.sub(r"^\[(.*); \d+\]$", r"\1", b.strip()))
            if re.match(r"Anonymous\d*$", fnm) and b in self.structs:
                self.deps(b, acc)
            elif b in self.structs or b in self.types:
                acc.append(b)
        return acc

    def emit_struct(self, name, out, done, inline=False):
        if name in done and not inline:
            return
        kind, packed, fields = self.structs[name]
        if not inline:
            done.add(name)
            for d in self.deps(name, []):
                if d in self.structs and d not in done:
                    self.emit_struct(d, out, done)
                elif d in self.types and d not in done:
                    self.emit_type(d, out, done)
            if packed:
                out.append("#pragma pack(push, 1)")
            out.append("typedef %s _rs_%s {" % (kind, name))
        else:
            out.append("    __extension__ %s {" % kind)
        for fnm, ft in fields:
            b = base(ft)
            if re.match(r"Anonymous\d*$", fnm) and b in self.structs:
                self.emit_struct(b, out, done, inline=True)
                continue
            if fnm == "_bitfield":
                c, s = self.ctype(ft, fnm)
                self.nbf = getattr(self, "nbf", 0) + 1
                out.append("    %s _bitfield_%d;" % (c, self.nbf))
                continue
            c, s = self.ctype(ft, fnm)
            out.append("    %s %s%s;" % (c, fnm, s))
        if not inline:
            out.append("} %s;" % name)
            if packed:
                out.append("#pragma pack(pop)")
        else:
            out.append("    };")

    def emit_type(self, name, out, done):
        if name in done:
            return
        done.add(name)
        rt = self.types[name]
        try:
            c, s = self.ctype(rt, name)
        except KeyError:
            c, s = "void *", ""
        if c == name:
            return
        out.append("typedef %s %s%s;" % (c, name, s))


def main():
    files = sys.argv[1:-1]
    outfn = sys.argv[-1]
    structs, types, consts, order = parse(files)
    tr = Tr(structs, types)
    out = ["/* generated from windows-rs bindings by tools/gen/rs2c.py - do not edit */",
           "typedef struct { float m[4][4]; } rs_Matrix4x4;"]
    done = set()
    # forward declare every struct so pointers work
    for n in order:
        kind = structs[n][0]
        out.append("%s _rs_%s;" % (kind, n))
    for n in order:
        if n.startswith("I") and n.endswith("_Vtbl"):
            continue
        tmp = []
        try:
            tr.emit_struct(n, tmp, done)
            out += tmp
        except KeyError as e:
            out.append("/* skipped %s: %s */" % (n, e))
            done.add(n)
    for n in types:
        tr.emit_type(n, out, done)
    # constants
    for name, typ, val in consts:
        if "GUID::from_u128" in val:
            m = re.search(r"0x([0-9a-f_]+)", val)
            h = m.group(1).replace("_", "")
            h = h.rjust(32, "0")
            l, w1, w2, rest = h[0:8], h[8:12], h[12:16], h[16:]
            b = [rest[k:k + 2] for k in range(0, 16, 2)]
            out.append("DEFINE_GUID(%s, 0x%s, 0x%s, 0x%s, %s);" %
                       (name, l, w1, w2, ", ".join("0x" + x for x in b)))
            continue
        m = re.match(r"(?:\w+\()?(-?(?:0x[0-9a-fA-F]+|\d+))(?:u8|u16|u32|u64|i8|i16|i32|i64|usize|isize)?\)?$", val)
        if m:
            out.append("#define %s (%s)" % (name, m.group(1)))
            continue
        m = re.match(r"(-?\d+\.\d+)f32$", val)
        if m:
            out.append("#define %s (%sf)" % (name, m.group(1)))
            continue
        out.append("/* const %s : %s = %s (not translated) */" % (name, typ, val))
    open(outfn, "w").write("\n".join(out) + "\n")
    print("structs:", len(structs), "types:", len(types), "consts:", len(consts), file=sys.stderr)


main()
