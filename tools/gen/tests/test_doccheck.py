#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Self-tests for tools/gen/doccheck.py: a small tree in a temporary
directory with one good and one faulty case of every kind of citation
the checker knows, the wording counts on a known text, and the census
on two commits of a temporary git repository (skipped without git)."""
import io
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

GEN = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(GEN))
import doccheck   # noqa: E402

failed = 0


def expect(cond, what):
    global failed
    if not cond:
        failed += 1
        print(f"FAIL {what}")


def write(root, name, text):
    p = Path(root) / name
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text, encoding="utf-8")


DESIGN = """# Design

Intro.

## 1. First

1. **Item one.** Text.
2. **Item two.** Text.

## 2. Second part

**Run-in title.** Text.

| Name | What |
| --- | --- |
| Cell title | text |

### 2.1 Sub

<a id="pinned"></a>
"""

HISTORY = """# History

- 2026-11-08, **driver tab T1: where it loads**. Text.
"""


def tree(files):
    root = tempfile.mkdtemp(prefix="doccheck")
    write(root, "docs/design.md", DESIGN)
    write(root, "docs/hw/history.md", HISTORY)
    write(root, "docs/history.md", "# History\n\nThe former `gone.md`.\n")
    write(root, "gl/design.md", "# GL\n\n## 5. State\n")
    for name, text in files.items():
        write(root, name, text)
    return root


def errors_of(files):
    root = tree(files)
    try:
        errs, _ = doccheck.check(doccheck.Tree(root))
        return errs
    finally:
        shutil.rmtree(root)


def case(what, files, n, word=None):
    errs = errors_of(files)
    expect(len(errs) == n, f"{what}: {n} errors expected, got {errs}")
    if word and errs:
        expect(word in errs[0], f"{what}: '{word}' expected in {errs[0]}")


# Markdown links and anchors
case("good link", {"docs/a.md": "# A\n\n[d](design.md#2-second-part), [p](design.md#pinned), [s](#a), [w](https://x.y/z.md)\n"}, 0)
case("link to a missing file", {"docs/a.md": "# A\n\n[d](nothing.md)\n"}, 1, "no such file")
case("link to a missing anchor", {"docs/a.md": "# A\n\n[d](design.md#3-third)\n"}, 1, "no anchor")
case("link in a code span or a fence", {"docs/a.md": "# A\n\n`[d](design.md#nope)`\n\n```\n[d](design.md#nope)\n```\n"}, 0)

# path citations
case("a document's citations", {"docs/a.md": "# A\n\nSee `design.md`, `docs/design.md`, `hw/history.md` and `gl/design.md`.\n"}, 0)
case("a missing document", {"docs/a.md": "# A\n\nSee `docs/nothing.md`.\n"}, 1, "no such document")
case("code: the folder's design", {"gl/tests/t.c": "/* gl/design.md 5, design.md section 5, docs/design.md 2.1 */\n"}, 0)
case("code: a bare name of another folder", {"gl/t.c": "/* history.md 2026-11-08 */\n"}, 1, "no such document")
case("code: a path that wraps", {"gl/t.c": "/* the state (docs/hw/\n * history.md 2026-11-08) */\n"}, 0)
case("code: a member access", {"gl/t.c": "x = lv[j].md + a.md;\n"}, 0)
case("a history file names files that are gone", {}, 0)
case("another repository's document", {"docs/a.md": "# A\n\nRCAGENT's `docs/usage.md`, the rcagent repository's docs/design.md \"Nothing\".\n"}, 0)
case("a gitignored file", {"gl/t.c": "/* issues/some-bug.md */\n"}, 1, "gitignored")
case("naming the gitignored place", {"docs/a.md": "# A\n\nBugs go to `issues/`, private notes to `journal.md`.\n"}, 0)

# section numbers, headings, dates
case("sections", {"gl/t.c": "/* docs/design.md section 2, docs/design.md 2.1, docs/design.md 1.2 (an item) */\n"}, 0)
case("a missing section", {"gl/t.c": "/* docs/design.md section 7 */\n"}, 1, "no section 7")
case("a missing item", {"gl/t.c": "/* docs/design.md 1.3 */\n"}, 1, "no section 1.3")
case("headings", {"gl/t.c": '/* docs/design.md "Second part", docs/design.md "Run-in title",\n'
                             ' * docs/design.md "Cell title", docs/design.md\n * "First" */\n'}, 0)
case("a missing heading", {"gl/t.c": '/* docs/design.md "Third part" */\n'}, 1, "no heading")
case("a missing heading on the next line", {"gl/t.c": '/* docs/design.md\n * "Third part" */\n'}, 1, "no heading")
case("a dated entry", {"gl/t.c": '/* docs/hw/history.md 2026-11-08, docs/hw/history.md "driver tab T1" */\n'}, 0)
case("a missing dated entry", {"gl/t.c": "/* docs/hw/history.md 2026-11-09 */\n"}, 1, "no entry")

# the archive is not a source: its citations are never errors
case("the archive as a source", {"docs/history/old.md": "# Old\n\nSee `docs/nothing.md` and docs/design.md section 9.\n"}, 0)

# anchors a Git host renders
expect(doccheck.slug("5.14 Seeing the screen") == "514-seeing-the-screen", "slug of a numbered heading")
expect(doccheck.slug("`make test`: what it runs") == "make-test-what-it-runs", "slug with a code span")

# wording counts
root = tree({"docs/a.md": "# A; b\n\nOne; two; `x; y`, `a wrapped\nspan; so far`.\n\n```\nthree;\n```\n\nIt no longer runs, as before. "
                          "It first runs `x`, says \"as before\". The nvagent, "
                          "(the owner, 2026-11-30), the owner's pid.\n\n| a | " + "word " * 101 + "|\n"})
try:
    res, notes = doccheck.stats(doccheck.Tree(root))
    a = res["docs/a.md"]
    expect(a.get("semicolons") == 2, f"semicolons in prose: {a}")
    expect(a.get("narrative") == 2, f"narrative phrases: {a}")
    expect(a.get("former") == 1, f"former names: {a}")
    expect(a.get("owner") == 1, f"the owner as a person: {a}")
    expect(a.get("cells") == 1, f"long cells: {a}")
    expect("docs/hw/history.md" not in res, "the archive is not counted")
finally:
    shutil.rmtree(root)

# strong words and openings
root = tree({"docs/b.md": "# B\n\nHere you find b. It never runs.\n\nIt must `never` stop, says \"always\". Never.\n\n"
                          "## Always\n\n| a | always |\n",
             "docs/c.md": "# C\n\nThis document describes c. You must read it.\n",
             "docs/d.md": "# D\n\nThe reference for d: it never stops.\n",
             "CLAUDE.md": "# Agents\n\nNever do this. Always that.\n",
             "docs/plans/p.md": "# P\n\nHere you find a plan that never ends.\n"})
try:
    res, notes = doccheck.stats(doccheck.Tree(root))
    b, c, d = res["docs/b.md"], res["docs/c.md"], res["docs/d.md"]
    expect(b.get("strong") == 4, f"strong words, not in a code span, a quotation or a heading: {b}")
    expect(not b.get("openings"), f"an opening that talks to the reader: {b}")
    expect(c.get("openings") == 1 and c.get("strong") == 1, f"a meta opening with you: {c}")
    expect(d.get("openings") == 1, f"an opening without you: {d}")
    expect(not res["CLAUDE.md"].get("strong") and not res["CLAUDE.md"].get("openings"), f"CLAUDE.md exempt: {res['CLAUDE.md']}")
    expect(not res["docs/plans/p.md"].get("strong") and not res["docs/plans/p.md"].get("openings"),
           f"a plan's strong words not counted: {res['docs/plans/p.md']}")
    expect(res["docs/history.md"].get("openings") == 1 and not res["docs/history.md"].get("strong"),
           f"a history file's opening counted: {res['docs/history.md']}")
    hits = list(doccheck.strong_hits((Path(root) / "docs/b.md").read_text(encoding="utf-8")))
    expect([(i, w) for i, w, _ in hits] == [(3, "never"), (5, "must"), (5, "Never"), (9, "always")], f"hits: {hits}")
finally:
    shutil.rmtree(root)

root = tree({"docs/long.md": "# Long\n\n" + "line\n" * 210, "docs/listed.md": "# Listed\n\n## Contents\n\n" + "line\n" * 210})
try:
    res, notes = doccheck.stats(doccheck.Tree(root))
    expect(len(notes) == 1 and "docs/long.md" in notes[0], f"contents list: {notes}")
finally:
    shutil.rmtree(root)

# census tokens
toks = doccheck.census_tokens("The suite has 82,397 checks in 204 s (2026-11-28), `gl-gpu\n  --all` at 0x614300, 2 min, 45 %.\n")
for t in ("82397", "204 s", "2026-11-28", "`gl-gpu --all`", "0x614300", "2 min", "45 %"):
    expect(t in toks, f"census token {t}: {sorted(toks)}")
expect("2026" not in toks, "a date is one token")

# census between two commits
if shutil.which("git"):
    root = tempfile.mkdtemp(prefix="doccheck")
    try:
        def git(*a):
            subprocess.run(("git", "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false") + a,
                           cwd=root, check=True, capture_output=True)
        git("init", "-q")
        write(root, "docs/a.md", "# A\n\nThe suite has 82397 checks and `ff` 1234 more, 77 % of them.\n")
        write(root, "docs/b.md", "# B\n")
        git("add", "-A")
        git("commit", "-q", "-m", "one")
        write(root, "docs/a.md", "# A\n\nThe suite's counts are in b.\n")
        write(root, "docs/b.md", "# B\n\n`ff` 1234 more.\n")
        buf = io.StringIO()
        rc = doccheck.census(root, "HEAD", None, [], out=buf)
        expect(rc == 1 and "lost 82397" in buf.getvalue() and "lost 77 %" in buf.getvalue()
               and "1234" not in buf.getvalue().split("\n")[0], f"census loss: {buf.getvalue()}")
        write(root, "ledger.txt", "82397 checks superseded, 77 % dropped\n")
        buf = io.StringIO()
        rc = doccheck.census(root, "HEAD", None, [os.path.join(root, "ledger.txt")], out=buf)
        expect(rc == 0, f"census with a ledger: {buf.getvalue()}")
    finally:
        shutil.rmtree(root)
else:
    print("test_doccheck: census: SKIP (no git)")

if failed:
    print(f"test_doccheck: {failed} FAILED")
    sys.exit(1)
print("test_doccheck: ok")
