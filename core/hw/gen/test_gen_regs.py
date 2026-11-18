#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
test_gen_regs.py - unit tests for gen_regs.py on small synthetic rnndb
files: rnn.c variant semantics, emission of arrays/stripes/groups/fields,
and that unsupported or inconsistent input fails loudly. Run by `make test`
(no ref/ needed).
"""
import sys
import tempfile
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_regs as g  # noqa: E402

fails = 0


def check(cond, what):
    global fails
    if not cond:
        fails += 1
        print(f"FAIL {what}")


HEAD = '<?xml version="1.0"?>\n<database xmlns="http://nouveau.freedesktop.org/">\n'
CHIPS = HEAD + """<enum name="chipset" bare="yes">
  <value value="0x50" name="G80"/> <value value="0x84" name="G84"/> <value value="0x92" name="G92"/>
  <value value="0x94" name="G94"/> <value value="0xa0" name="G200"/>
</enum>
<enum name="obj-class" bare="yes" varset="chipset">
  <value value="0x5097" name="G80_3D" variants="G80:G200"/>
  <value value="0x8297" name="G84_3D" variants="G84:G200"/>
  <value value="0x8397" name="G200_3D" variants="G200-"/>
</enum></database>
"""


def build(body, select=None, variants=None, extra_files=None):
    """Parse a one-file database and emit its NV_MMIO domain; returns
    {macro: value text} or raises RnnError."""
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        (root / "chips.xml").write_text(CHIPS)
        (root / "t.xml").write_text(HEAD + '<import file="chips.xml"/>\n' + body + "</database>\n")
        for name, text in (extra_files or {}).items():
            (root / name).write_text(text)
        db = g.Database(root)
        g.parse_file(db, "t.xml")
        g.validate(db)
        sel = g.Selection(db, variants or {"chipset": "G92"})
        names = {}
        out = g.Out("t.h", "NV", names)
        g.Emitter(db, sel, out).domain(db.domains["NV_MMIO"], select)
        # shared enums/bitsets the domain names, as generate() puts them in nv50_defs.h
        defs = g.Out("d.h", "NV", names)
        em = g.Emitter(db, sel, defs)
        queue, done = list(out.refs), set()
        while queue:
            n = queue.pop(0)
            if n in done:
                continue
            done.add(n)
            if n in db.bitsets:
                em.bitset(db.bitsets[n])
            else:
                em.enum(db.enums[n])
            queue += [r for r in defs.refs if r not in done]
        return {k: v[0] for k, v in names.items()}


def raises(fn, what):
    try:
        fn()
    except g.RnnError:
        return
    check(False, f"{what}: no error raised")


def test_variants():
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "c.xml").write_text(CHIPS)
        db = g.Database(d)
        g.parse_file(db, "c.xml")
        en = db.enums["chipset"]
        pv = g.parse_variants
        check(pv(en, "G84:G94", "t") == {1, 2}, "A:B excludes B")
        check(pv(en, "G84-G94", "t") == {1, 2, 3}, "A-B includes B")
        check(pv(en, "G92-", "t") == {2, 3, 4}, "A- runs to the end")
        check(pv(en, ":G92", "t") == {0, 1}, ":B starts at the beginning")
        check(pv(en, "G80 G200", "t") == {0, 4}, "list of single variants")
        check(pv(en, "G80:G84 G94-", "t") == {0, 3, 4}, "several ranges")
        raises(lambda: pv(en, "G93", "t"), "unknown variant")


def test_emission():
    m = build("""
<bitset name="shared_bs"><bitfield pos="0" name="A"/></bitset>
<group name="grp"><reg32 offset="0x8" name="IN_GROUP"/></group>
<domain name="NV_MMIO" bare="yes" prefix="chipset">
  <array offset="0x1000" name="BLK" stride="0x1000" length="1">
    <reg32 offset="0x0" name="R" shr="4">
      <bitfield low="0" high="7" name="F" shr="8"/>
      <bitfield pos="31" name="B"/>
      <bitfield low="8" high="9" name="E">
        <value value="1" name="ONE"/>
        <value value="2" name="TWO" variants="G94-"/>
      </bitfield>
    </reg32>
    <reg32 offset="0x4" name="OLD" variants="G80:G92"/>
    <reg32 offset="0x4" name="NEW" variants="G92-"/>
    <reg32 offset="0x10" name="TAB" length="4"/>
    <array offset="0x100" name="SUB" stride="0x20" length="2">
      <reg32 offset="0x4" name="X" length="3" stride="8"/>
    </array>
    <stripe offset="0x200"><use-group name="grp"/></stripe>
    <reg32 offset="0x300" name="T" type="shared_bs"/>
    <reg64 offset="0x308" name="W"><bitfield low="40" high="47" name="HI"/></reg64>
  </array>
</domain>
""")
    want = {
        "NV_BLK": "0x00001000", "NV_BLK__ESIZE": "0x00001000",
        "NV_BLK_R": "0x00001000", "NV_BLK_R__SHR": "4",
        "NV_BLK_R_F__MASK": "0x000000ff", "NV_BLK_R_F__SHIFT": "0", "NV_BLK_R_F__SHR": "8",
        "NV_BLK_R_B": "0x80000000",
        "NV_BLK_R_E__MASK": "0x00000300", "NV_BLK_R_E__SHIFT": "8", "NV_BLK_R_E_ONE": "0x00000100",
        "NV_BLK_NEW": "0x00001004",
        "NV_BLK_TAB": "(0x00001010UL + 0x4UL*(i0))", "NV_BLK_TAB__ESIZE": "0x00000004", "NV_BLK_TAB__LEN": "0x00000004",
        "NV_BLK_SUB": "(0x00001100UL + 0x20UL*(i0))", "NV_BLK_SUB__ESIZE": "0x00000020", "NV_BLK_SUB__LEN": "0x00000002",
        "NV_BLK_SUB_X": "(0x00001104UL + 0x20UL*(i0) + 0x8UL*(i1))",
        "NV_BLK_SUB_X__ESIZE": "0x00000008", "NV_BLK_SUB_X__LEN": "0x00000003",
        "NV_BLK_IN_GROUP": "0x00001208",
        "NV_BLK_T": "0x00001300", "NV_shared_bs_A": "0x00000001",
        "NV_BLK_W": "0x00001308", "NV_BLK_W_HI__MASK": "0x0000ff0000000000ULL", "NV_BLK_W_HI__SHIFT": "40",
    }
    for k, v in want.items():
        check(m.get(k) == v, f"emission: {k} = {m.get(k)!r}, want {v!r}")
    check("NV_BLK_OLD" not in m, "variant G80:G92 excluded for G92")
    check("NV_BLK_R_E_TWO" not in m, "value variant G94- excluded for G92")
    extra = set(m) - set(want)
    check(not extra, f"unexpected macros {sorted(extra)}")


def test_varsets():
    """Cases from the 2026-10-24 review (adv.py D, D2, E, E2, G, G2, U, V),
    expected sets agreed with the librnn oracle (tools/gen/rnnwalk.c). They
    pin prep()'s inheritance of dead/varsets/varset between parent and child."""
    both = {"chipset": "G92", "obj-class": "G84_3D"}
    cases = [
        ("D: varset switch to obj-class, bare variants on children use the chipset prefix enum",
         '<domain name="NV_MMIO" bare="yes" prefix="chipset"><stripe varset="obj-class" variants="G84_3D-">'
         '<reg32 offset="0" name="R" variants="G92-"/><reg32 offset="4" name="S" variants="G200-"/></stripe></domain>',
         both, {"NV_R": "0x00000000"}),
        ("D2: same stripe, class G80_3D selected: stripe dead",
         '<domain name="NV_MMIO" bare="yes" prefix="chipset"><stripe varset="obj-class" variants="G84_3D-">'
         '<reg32 offset="0" name="R" variants="G92-"/></stripe><reg32 offset="8" name="Z"/></domain>',
         {"chipset": "G92", "obj-class": "G80_3D"}, {"NV_Z": "0x00000008"}),
        ("E: no prefix enum, children inherit the parent's varset",
         '<domain name="NV_MMIO" bare="yes"><stripe varset="obj-class" variants="G84_3D-">'
         '<reg32 offset="0" name="R" variants="G200_3D-"/><reg32 offset="4" name="S" variants="G84_3D"/></stripe></domain>',
         both, {"NV_S": "0x00000004"}),
        ("E2: nested switch back to chipset and again to obj-class",
         '<domain name="NV_MMIO" bare="yes"><stripe varset="obj-class" variants="G84_3D-">'
         '<stripe varset="chipset" variants="G94-"><reg32 offset="0" name="R"/></stripe>'
         '<stripe varset="chipset" variants="G84-"><reg32 offset="4" name="S" variants="G92"/>'
         '<reg32 offset="8" name="T" varset="obj-class" variants="G200_3D"/></stripe></stripe></domain>',
         both, {"NV_S": "0x00000004"}),
        ("G: shared bitset with field variants",
         '<bitset name="bs" prefix="chipset"><bitfield pos="0" name="A"/><bitfield pos="1" name="B" variants="G94-"/>'
         '<bitfield low="4" high="7" name="C" variants="G84-G92"><value value="3" name="X"/></bitfield></bitset>'
         '<domain name="NV_MMIO" bare="yes" prefix="chipset"><reg32 offset="0" name="R" type="bs"/></domain>',
         None, {"NV_R": "0x00000000", "NV_bs_A": "0x00000001", "NV_bs_C__MASK": "0x000000f0",
                "NV_bs_C__SHIFT": "4", "NV_bs_C_X": "0x00000030"}),
        ("G2: shared bitset with its own varset, referenced from a prefixed domain",
         '<bitset name="bs" varset="chipset"><bitfield pos="0" name="A"/><bitfield pos="1" name="B" variants="G94-"/></bitset>'
         '<domain name="NV_MMIO" bare="yes" prefix="chipset"><reg32 offset="0" name="R" type="bs"/></domain>',
         None, {"NV_R": "0x00000000", "NV_bs_A": "0x00000001"}),
        ("U: array dead via obj-class, child alive via chipset: dead parent wins",
         '<domain name="NV_MMIO" bare="yes" prefix="chipset"><array offset="0" name="A" stride="4" length="2" '
         'varset="obj-class" variants="G200_3D-"><reg32 offset="0" name="R" varset="chipset" variants="G92-"/>'
         '</array></domain>', both, {}),
        ("V: two varsets constrain one element",
         '<domain name="NV_MMIO" bare="yes" prefix="chipset"><stripe varset="obj-class" variants="G84_3D">'
         '<stripe varset="chipset" variants="G92"><reg32 offset="0" name="R"/></stripe></stripe></domain>',
         both, {"NV_R": "0x00000000"}),
    ]
    for what, body, variants, want in cases:
        try:
            got = build(body, variants=variants)
        except g.RnnError as e:
            check(False, f"{what}: error {e}")
            continue
        check(got == want, f"{what}: got {got}, want {want}")


def test_prep():
    """prep() itself, as rnn.c prepvarinfo(): with one selected variant,
    a dead parent already hides its children and a parent constraint that
    excludes the variant kills the parent, so inheritance of dead and of
    the varset sets is not visible in emitted headers; check it directly."""
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "c.xml").write_text(CHIPS)
        db = g.Database(d)
        g.parse_file(db, "c.xml")

        def va(prefix=None, varset=None, variants=None):
            v = g.VarAttrs()
            v.prefix, v.varset, v.variants = prefix, varset, variants
            return v
        dom = g.prep(db, va(prefix="chipset"), None, "dom")
        parent = g.prep(db, va(variants="G80:G92"), dom, "parent")          # allows G80, G84
        child = g.prep(db, va(variants="G84-"), parent, "child")             # own range G84..G200, inherited G80..G84
        check(child.varsets.get("chipset") == {1}, f"child intersects parent's set: {child.varsets}")
        none = g.prep(db, va(variants="G92-"), parent, "none")
        check(none.dead, "empty intersection with the parent is dead")
        below = g.prep(db, va(), none, "below")
        check(below.dead, "child of a dead element is dead")
        sw = g.prep(db, va(varset="obj-class", variants="G84_3D"), parent, "sw")
        check(sw.varsets.get("chipset") == {0, 1} and sw.varsets.get("obj-class") == {1},
              f"switching varset keeps the inherited chipset set: {sw.varsets}")
        inner = g.prep(db, va(variants="G84"), sw, "inner")
        check(inner.varsets.get("chipset") == {1}, "bare variants under a prefix enum use the prefix enum")


def test_selection():
    body = """<domain name="NV_MMIO" bare="yes">
  <array offset="0x0" name="A" stride="0x100" length="1"><reg32 offset="0" name="R1"/><reg32 offset="4" name="R2"/></array>
  <array offset="0x100" name="B" stride="0x100" length="1"><reg32 offset="0" name="R1"/></array>
</domain>
"""
    m = build(body, select=["A.R2", "B"])
    check(set(m) == {"NV_A_R2", "NV_B", "NV_B__ESIZE", "NV_B_R1"}, f"selection: {sorted(m)}")
    raises(lambda: build(body, select=["C"]), "pattern matching nothing")


def test_failures():
    ok = '<domain name="NV_MMIO" bare="yes"><reg32 offset="0" name="R"/></domain>'
    build(ok)
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><reg32 offset="0" name="R" colour="red"/></domain>'),
           "unknown attribute")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><reg24 offset="0" name="R"/></domain>'),
           "unknown tag")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><reg32 offset="0" name="R" type="nosuch"/></domain>'),
           "unknown type")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes" prefix="chipset">'
                         '<reg32 offset="0" name="R" variants="NV99-"/></domain>'), "unknown variant")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><reg32 offset="0" name="R" variants="G92"/></domain>'),
           "variants without varset")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><array offset="0" name="A" length="2">'
                         '<reg32 offset="0" name="R"/></array></domain>'), "array without stride")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><reg32 offset="0" name="R"/>'
                         '<reg32 offset="4" name="R"/></domain>'), "same macro, different values")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><reg32 offset="0" name="R">'
                         '<bitfield pos="0" name="F"/><bitfield pos="1" name="F"/></reg32></domain>'),
           "duplicate bitfield name")
    raises(lambda: build('<domain name="NV_MMIO" bare="yes"><use-group name="nope"/></domain>'), "missing group")
    raises(lambda: build('<import file="missing.xml"/>' + ok), "import outside the snapshot")
    raises(lambda: build('<enum name="vs"><value name="X"/></enum>'
                         '<domain name="NV_MMIO" bare="yes" varset="vs"><reg32 offset="0" name="R" variants="X"/>'
                         '</domain>'), "varset without a selected variant")


def test_16bit():
    """Every indexed macro of the committed headers, at its largest index,
    must equal the generator's offset when compiled by the 16-bit Open
    Watcom compiler (int is 16 bits there). Static assertions, so a wrong
    value is a compile error. Skipped if Watcom is not installed."""
    import os
    import subprocess
    root = Path(__file__).resolve().parents[3]
    watcom = Path(os.environ.get("WATCOM", "/opt/watcom"))
    tools = [t for t in ("wcc", "wcc386") if (watcom / "binl64" / t).exists()]
    if not tools:
        print("test_gen_regs: Open Watcom not found, 16-bit index check skipped")
        return
    _, outs = g.generate(root / "core" / "hw" / "gen" / "rnndb", None, write=False)
    lines = []
    n = 0
    for name, out in outs.items():
        lines.append(f'#include "hw/{name}"')
    for name, out in outs.items():
        for e in out.manifest:
            if not e["strides"]:
                continue
            idx = [k - 1 for k in e["lens"]]
            want = e["offset"] + sum(i * st for i, st in zip(idx, e["strides"]))
            args = ", ".join(str(i) for i in idx)
            lines.append(f"typedef char a{n}[((unsigned long)({e['macro']}({args})) == 0x{want:x}UL) ? 1 : -1];")
            n += 1
    env = dict(os.environ, WATCOM=str(watcom), INCLUDE=str(watcom / "h"),
               PATH=f"{watcom / 'binl64'}:{os.environ.get('PATH', '')}")
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "idx16.c"
        c.write_text("\n".join(lines) + "\n")
        for t in tools:
            cmd = [t, "-q", "-za99", f"-i={root / 'core'}", f"-fo={d}/{t}.obj", str(c)]
            if t == "wcc":
                cmd.insert(1, "-ml")
            r = subprocess.run(cmd, capture_output=True, text=True, env=env, cwd=d)
            check(r.returncode == 0, f"{t}: indexed macros wrong at 16/32-bit: {(r.stdout + r.stderr)[:600]}")
    print(f"test_gen_regs: {n} indexed macros checked with {', '.join(tools)}")


def main():
    test_variants()
    test_emission()
    test_varsets()
    test_prep()
    test_selection()
    test_failures()
    test_16bit()
    if fails:
        print(f"test_gen_regs: {fails} failure(s)")
        return 1
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
