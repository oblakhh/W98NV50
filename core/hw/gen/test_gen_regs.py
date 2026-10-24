#!/usr/bin/env python3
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
        out = g.Out("t.h", "NV", {})
        g.Emitter(db, sel, out).domain(db.domains["NV_MMIO"], select)
        return {k: v[0] for k, v in out.names.items()}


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
        "NV_BLK_TAB": "(0x00001010 + 0x4*(i0))", "NV_BLK_TAB__ESIZE": "0x00000004", "NV_BLK_TAB__LEN": "0x00000004",
        "NV_BLK_SUB": "(0x00001100 + 0x20*(i0))", "NV_BLK_SUB__ESIZE": "0x00000020", "NV_BLK_SUB__LEN": "0x00000002",
        "NV_BLK_SUB_X": "(0x00001104 + 0x20*(i0) + 0x8*(i1))",
        "NV_BLK_SUB_X__ESIZE": "0x00000008", "NV_BLK_SUB_X__LEN": "0x00000003",
        "NV_BLK_IN_GROUP": "0x00001208",
        "NV_BLK_T": "0x00001300",
        "NV_BLK_W": "0x00001308", "NV_BLK_W_HI__MASK": "0x0000ff0000000000ULL", "NV_BLK_W_HI__SHIFT": "40",
    }
    for k, v in want.items():
        check(m.get(k) == v, f"emission: {k} = {m.get(k)!r}, want {v!r}")
    check("NV_BLK_OLD" not in m, "variant G80:G92 excluded for G92")
    check("NV_BLK_R_E_TWO" not in m, "value variant G94- excluded for G92")
    extra = set(m) - set(want)
    check(not extra, f"unexpected macros {sorted(extra)}")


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


def main():
    test_variants()
    test_emission()
    test_selection()
    test_failures()
    if fails:
        print(f"test_gen_regs: {fails} failure(s)")
        return 1
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
