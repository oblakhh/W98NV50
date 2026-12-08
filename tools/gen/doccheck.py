#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The documentation checker (make doc-check, part of make test).

    doccheck.py [--root DIR]            links and citations, the wording summary
    doccheck.py --stats                 the wording counts per file
    doccheck.py --hits FILE ...         each strong word of a file with its line
    doccheck.py --update-baseline       write the counts to doccheck-baseline.json
    doccheck.py --census REV [REV2]     numbers, dates and code spans the documents
                [--ledger FILE ...]     lose between REV and REV2 (default: the
                                        working tree)

The check reads every tracked text file outside ref/ and the archive
(docs/history/, docs/hw/history.md, which are never edited) and reports as
an error, with exit status 1:

  - a relative Markdown link whose file or anchor does not exist (anchors
    are the slugs a Git host renders, or an <a id>);
  - a citation of a .md file, in a code comment or a document, that does
    not resolve.  A document may name a file by a path relative to itself,
    to the repository root or to docs/, or by a unique tail of its path.
    Code names it by a path relative to the source file's folder or one of
    its parents, or to the repository root;
  - a cited section number ("docs/design.md section 9", "architecture.md
    2.4") that is neither a numbered heading nor a numbered item under one;
  - a quoted heading (docs/hw/card.md "Clocks") that is neither a heading,
    a bold run-in title, a table's first cell nor an <a id>;
  - a dated entry ("docs/hw/history.md 2026-11-08") whose date the file
    does not hold;
  - a gitignored file (issues/, tmp/) cited by name as the source of a fact.

Warnings do not fail: a wording count above the committed baseline
(doccheck-baseline.json: semicolons in prose, narrative phrases, former
tool names, hashes of this repository's commits, the owner named as a
person, table cells over 100 words, strong words, openings that do not
talk to the reader), a file over 200 lines without a contents list, and
more citations of archived plans in code than the baseline holds.

The strong words are "never", "must" and "always" in prose (code spans,
quotations and fenced code left out), counted in every live document but
CLAUDE.md, the history files and the plans. An opening is the first
paragraph after a document's title. It counts when it has no "you" or
"your", or when it speaks about the document or its audience ("It is
for", "This document describes", "The single list"). CLAUDE.md, written
for agents, is left out of the openings.

The census extracts every number of three or more digits, every number
with a unit, every date and every code span from the documents changed
between two revisions, and lists the ones the newer tree holds nowhere
(any tracked file, or a --ledger file).  Exit status 1 when one is lost.
Python 3 standard library only.
"""
import argparse
import collections
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BASELINE = os.path.join(HERE, "doccheck-baseline.json")

ARCHIVE_DIRS = ("docs/history/",)
ARCHIVE_FILES = ("docs/hw/history.md",)
SKIP_DIRS = ("ref/", "tools/gen/tests/")
SKIP_FILES = ("tools/gen/doccheck.py", "tools/gen/doccheck-baseline.json")
WALK_SKIP = {".git", "ref", "build", "tmp", "issues", ".claude", ".idea",
             "__pycache__", "out", "deploy"}

# A cited name (by its file name) that stands for another file.  None is
# left: a file that goes away has its citations re-pointed first.
ALIASES = {}

# Files of other repositories that the documents name: RCAGENT's.
ALLOW = {"docs/usage.md", "docs/protocol.md", "rcinput/SOURCES.md"}

# Gitignored places.  Naming the place is fine, citing a file in it is not.
IGNORED_PLACES = ("issues/", "tmp/")

PATH_RE = re.compile(r"(?<![\w/.-])((?:\.\./|\./)*(?:[A-Za-z0-9_.-]+/)*[A-Za-z0-9_.-]+\.md)\b")
SEC_RE = re.compile(r"^[)`\]*]*\s*,?\s*(?:sections?|§|sec\.)\s*(\d+(?:\.\d+)*)"
                    r"|^[)`\]*]*\s+(\d+(?:\.\d+)+)\b"
                    r"|^[)`\]*]*\s*§\s*(\d+(?:\.\d+)*)")
QUOTE_RE = re.compile(r'^[)`\]*]*,?\s*(?:section\s+)?"([^"]{3,120})"')
DATE_RE = re.compile(r"^[)`\]*]*,?\s*(20\d\d-\d\d-\d\d)\b")
LINK_RE = re.compile(r"(?<!\!)\[[^\]\n]*\]\(([^)\s]+)\)")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
ANCHOR_ID_RE = re.compile(r'<a\s+(?:id|name)="([^"]+)"')

STATS = collections.OrderedDict([
    ("semicolons", "semicolons in prose"),
    ("narrative", "narrative phrases"),
    ("former", "former tool names"),
    ("hashes", "build hashes"),
    ("owner", "the owner as a person"),
    ("cells", "table cells over 100 words"),
    ("strong", "strong words"),
    ("openings", "openings that do not talk to you"),
])
# "first run" counts as a noun only: "first runs `flip_poll`" is a verb.
NARRATIVE_RE = re.compile(
    r"\b(?:so far|first runs?(?!\s+[`a-z])|first results?|no longer|as before|this time|for now|"
    r"currently|until now|by now)\b", re.I)
FORMER_RE = re.compile(r"\b(?:nvagent|nvinput|nvremote)", re.I)
# The strong words, and an opening that speaks about the document or its
# audience instead of to the reader.
STRONG_RE = re.compile(r"\b(?:never|must|always)\b", re.I)
YOU_RE = re.compile(r"\b(?:you|your)\b", re.I)
META_RE = re.compile(
    r"\bit is (?:written )?for\b|\bis for (?:whoever|anyone|a developer|developers|contributors|users)"
    r"|\bfor whoever\b|\bthis (?:document|file|folder|directory|page|readme) (?:describes|defines|records|says|holds|is the)"
    r"|\bthe single list\b|\bthe (?:developer|technical) (?:documentation|reference)\b"
    r"|\bthe reference for\b", re.I)
HASH_RE = re.compile(r"(?<![\w.#/-])(?=[0-9a-f]*[a-f])(?=[0-9a-f]*[0-9])[0-9a-f]{7}(?![\w-])")
OWNER_RE = re.compile(
    r"\b(?:by|for|on|with|only|,) the owner\b(?!'s (?:pid|channel|lock|process|thread))"
    r"|\(the owner[,)]"
    r"|\bthe owner's (?:decision|rule|choice|sign-off|look|report|questions?|conditions|"
    r"findings|wording|answers?|to confirm|capture|analog|monitor)"
    r"|\bthe owner (?:played|approved|judged|watched|changes|corrects|takes|signed|has|"
    r"decides|agreed|confirms)\b"
    r"|\|\s*the owner\s*\|"
    r"|^#+ Owner\b", re.I)

NUM_UNITS = (r"%|ms|µs|us|ns|s|min|h|Hz|kHz|MHz|GHz|kB|KB|MB|GB|KiB|MiB|GiB|bytes?|bpp|fps|"
             r"px|bits?|°C|mV|V|W|words?|lines?|checks?|scenes?|draws?|frames?|names?|"
             r"files?|tests?|times|x")
CENSUS_UNIT_RE = re.compile(r"(?<![\w.,])(\d+(?:\.\d+)?)\s?(" + NUM_UNITS + r")(?![\w])")
CENSUS_HEX_RE = re.compile(r"(?<![\w])0x[0-9a-fA-F_]+")
CENSUS_NUM_RE = re.compile(r"(?<![\w.])(?:\d{1,3}(?:,\d{3})+|\d+)(?:\.\d+)?(?![\w])")
CENSUS_DATE_RE = re.compile(r"\b20\d\d-\d\d-\d\d\b")
SPAN_RE = re.compile(r"`([^`]+)`")


def is_archive(path):
    return path.startswith(ARCHIVE_DIRS) or path in ARCHIVE_FILES


def is_history(path):
    return os.path.basename(path) == "history.md"


def is_reference(path):
    """A live document that is neither a history file, a plan nor the
    agents' instructions (CLAUDE.md, which names former names on purpose)."""
    return (not is_archive(path) and not is_history(path) and not path.startswith("docs/plans/")
            and path != "CLAUDE.md")


class Tree:
    """The files of one tree: the working tree, or a revision read with git."""

    def __init__(self, root, rev=None):
        self.root = root
        self.rev = rev
        self.files = self._list()
        self.fileset = set(self.files)
        self.md = [f for f in self.files if f.endswith(".md")]
        self.mdset = set(self.md)
        self._text = {}
        self._anch = {}
        self._commit = {}
        self.tails = collections.defaultdict(list)
        for f in self.md:
            parts = f.split("/")
            for i in range(len(parts)):
                self.tails["/".join(parts[i:])].append(f)

    def _git(self, *args):
        r = subprocess.run(("git",) + args, cwd=self.root, capture_output=True)
        if r.returncode != 0:
            raise OSError(r.stderr.decode("utf-8", "replace").strip())
        return r.stdout

    def _list(self):
        try:
            if self.rev:
                out = self._git("ls-tree", "-r", "--name-only", "-z", self.rev)
            else:
                out = self._git("ls-files", "-co", "--exclude-standard", "-z")
            names = [n for n in out.decode("utf-8", "replace").split("\0") if n]
            if not self.rev:
                names = [n for n in names if os.path.isfile(os.path.join(self.root, n))]
            return sorted(n for n in names if not n.startswith(".claude/") and not n.startswith(".idea/"))
        except (OSError, FileNotFoundError):
            if self.rev:
                raise
        names = []
        for d, dirs, fs in os.walk(self.root):
            dirs[:] = [x for x in dirs if x not in WALK_SKIP]
            for f in fs:
                names.append(os.path.relpath(os.path.join(d, f), self.root).replace(os.sep, "/"))
        return sorted(names)

    def text(self, path):
        """The file's text, or None for a binary or unreadable file."""
        if path not in self._text:
            try:
                if self.rev:
                    raw = self._git("show", "%s:%s" % (self.rev, path))
                else:
                    with open(os.path.join(self.root, path), "rb") as fh:
                        raw = fh.read()
                self._text[path] = None if b"\0" in raw[:4096] else raw.decode("utf-8")
            except (OSError, UnicodeDecodeError):
                self._text[path] = None
        return self._text[path]

    def is_commit(self, word):
        """Whether a 7-digit hex word names a commit of this repository."""
        if word not in self._commit:
            try:
                self._commit[word] = self._git("cat-file", "-t", word).strip() == b"commit"
            except (OSError, FileNotFoundError):
                self._commit[word] = False
        return self._commit[word]

    def exists(self, path):
        if path in self.fileset:
            return True
        if self.rev:
            return any(f.startswith(path.rstrip("/") + "/") for f in self.files)
        return os.path.exists(os.path.join(self.root, path))

    def anchors(self, path):
        if path not in self._anch:
            self._anch[path] = Anchors(self.text(path) or "")
        return self._anch[path]


def unfenced(text):
    """(line number, line) for every line outside fenced code blocks."""
    fence = False
    for i, line in enumerate(text.split("\n"), 1):
        if line.lstrip().startswith("```"):
            fence = not fence
            continue
        if not fence:
            yield i, line


def norm(s):
    s = s.replace("`", "").replace("’", "'").replace("*", "")
    return re.sub(r"\s+", " ", s).strip().rstrip(".:").lower()


def slug(heading):
    s = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", heading)
    s = s.replace("`", "").replace("*", "").strip().lower()
    s = re.sub(r"[^\w\- ]", "", s, flags=re.UNICODE)
    return s.replace(" ", "-")


class Anchors:
    """What a document can be cited by."""

    def __init__(self, text):
        self.titles = set()      # normalised headings, bold run-ins, first cells, ids
        self.heads = []          # heading texts
        self.slugs = set()
        self.lines = text.split("\n")
        self.text = text
        seen = collections.Counter()
        for _, line in unfenced(text):
            m = HEADING_RE.match(line)
            if m:
                h = m.group(2)
                self.heads.append(h)
                self.titles.add(norm(h))
                s = slug(h)
                self.slugs.add(s if not seen[s] else "%s-%d" % (s, seen[s]))
                seen[s] += 1
                continue
            for b in re.findall(r"\*\*([^*]{2,160})\*\*", line):
                self.titles.add(norm(b))
            if line.lstrip().startswith("|"):
                cell = line.strip().strip("|").split("|")[0]
                if cell.strip():
                    self.titles.add(norm(cell))
            for a in ANCHOR_ID_RE.findall(line):
                self.slugs.add(a)
                self.titles.add(norm(a))

    def has_title(self, quoted):
        q = norm(quoted)
        return any(q == t or t.startswith(q) or q in t for t in self.titles)

    def has_section(self, num):
        pat = re.compile(r"(?:§\s*)?" + re.escape(num) + r"(?:[.\s:)a-z]|$)")
        if any(pat.match(h) for h in self.heads):
            return True
        if "." not in num:
            return False
        top, _, item = num.rpartition(".")
        head = re.compile(r"#{1,6} (?:§\s*)?" + re.escape(top) + r"(?:[.\s:)]|$)")
        entry = re.compile(r"\s{0,3}(?:\*\*)?" + re.escape(item) + r"[.)]")
        inside = False
        for line in self.lines:
            if re.match(r"#{1,6} ", line):
                inside = bool(head.match(line))
            elif inside and entry.match(line):
                return True
        return False


def resolve(tree, src, ref):
    """The tracked .md file a citation names, or None."""
    is_doc = src.endswith(".md")
    ref = ALIASES.get(os.path.basename(ref), ref)
    cands = [os.path.normpath(os.path.join(os.path.dirname(src), ref)), os.path.normpath(ref)]
    if is_doc:
        cands.append(os.path.normpath(os.path.join("docs", ref)))
    else:
        d = os.path.dirname(src)
        while d:
            d = os.path.dirname(d)
            cands.append(os.path.normpath(os.path.join(d, ref)))
    for c in cands:
        c = c.replace(os.sep, "/")
        if c in tree.mdset:
            return c
    if is_doc:
        tail = os.path.normpath(ref).replace(os.sep, "/")
        while tail.startswith("../"):
            tail = tail[3:]
        hits = tree.tails.get(tail, [])
        if len(hits) == 1:
            return hits[0]
        live = [h for h in hits if not is_archive(h)]
        if len(live) == 1:
            return live[0]
        if hits and os.path.basename(tail) in ("README.md", "design.md", "history.md", "SOURCES.md"):
            return hits[0]      # "a README.md per tool folder": a kind of file, not one file
    return None


def checked_sources(tree):
    for f in tree.files:
        if f.startswith(SKIP_DIRS) or f in SKIP_FILES or is_archive(f):
            continue
        text = tree.text(f)
        if text is not None:
            yield f, text


def comment_tail(lines, i, rest):
    """The text after a citation, continued on the next line without its
    comment leader, for a heading or "section N" that wraps."""
    if i + 1 < len(lines):
        nxt = re.sub(r"^\s*(?:\*+|//+|#+|;+|--|>)?\s*", "", lines[i + 1])
        return rest.rstrip() + " " + nxt
    return rest


def check(tree, out=sys.stdout):
    """Links and citations.  Returns (errors, archived-plan citations in code)."""
    errors = []
    plan_cites = 0
    for src, text in checked_sources(tree):
        is_doc = src.endswith(".md")
        clike = src.endswith((".c", ".h", ".inc", ".asm"))
        lines = text.split("\n")
        fence = False
        for i, line in enumerate(lines):
            if is_doc and line.lstrip().startswith("```"):
                fence = not fence
            if is_doc and not fence:
                for m in LINK_RE.finditer(re.sub(r"`[^`]*`", lambda c: " " * len(c.group(0)), line)):
                    err = check_link(tree, src, m.group(1))
                    if err:
                        errors.append("%s:%d: %s" % (src, i + 1, err))
            for m in PATH_RE.finditer(line):
                ref = m.group(1)
                base = os.path.basename(ref)
                if is_doc and line[:m.start()].endswith("]("):
                    continue    # a link's target, checked as a link
                if not m.start() or not line[:m.start()].strip(" \t*/#;>(`-"):
                    # a path that wraps: "(docs/history/plans/" ends the line before
                    wm = re.search(r"(?<![\w.-])((?:[A-Za-z0-9_.-]+/)+)$", lines[i - 1]) if i else None
                    if wm and "/" not in ref:
                        ref = wm.group(1) + ref
                if ref.startswith("ref/") or base == "journal.md" or ref in ALLOW or "rcagent/" in ref:
                    continue
                if re.search(r"rcagent", line[max(0, m.start() - 48):m.start()], re.I):
                    continue    # a document of the RCAGENT repository
                if ref.startswith(IGNORED_PLACES):
                    errors.append("%s:%d: cites the gitignored file %s (state the fact, name no file)"
                                  % (src, i + 1, ref))
                    continue
                if clike and "/" not in ref and len(base) <= 5 and base not in tree.tails:
                    continue    # a member access (lv[j].md), not a file
                tgt = resolve(tree, src, ref)
                if tgt is None:
                    if is_history(src) or src.startswith("docs/plans/"):
                        continue    # a history file names files that are gone, a plan files to come
                    errors.append("%s:%d: %s: no such document" % (src, i + 1, ref))
                    continue
                if not is_doc and tgt.startswith("docs/history/plans/"):
                    plan_cites += 1
                if is_archive(src):
                    continue
                anch = tree.anchors(tgt)
                rest = line[m.end():]
                sm = SEC_RE.match(rest)
                if sm:
                    num = next(g for g in sm.groups() if g)
                    if not anch.has_section(num):
                        errors.append("%s:%d: %s has no section %s" % (src, i + 1, tgt, num))
                qm = QUOTE_RE.match(rest) or (
                    re.match(r"^[)`\]*]*,?\s*$", rest) and QUOTE_RE.match(comment_tail(lines, i, rest)))
                if qm and not anch.has_title(qm.group(1)):
                    errors.append('%s:%d: %s has no heading "%s"' % (src, i + 1, tgt, qm.group(1)))
                dm = DATE_RE.match(rest)
                if dm and is_history(tgt) and dm.group(1) not in anch.text:
                    errors.append("%s:%d: %s has no entry of %s" % (src, i + 1, tgt, dm.group(1)))
    return errors, plan_cites


def check_link(tree, src, target):
    if re.match(r"[a-z][a-z0-9+.-]*:", target) or target.startswith("<"):
        return None
    path, _, anchor = target.partition("#")
    if path:
        tgt = os.path.normpath(os.path.join(os.path.dirname(src), path)).replace(os.sep, "/")
        if tgt.startswith(".."):
            return None         # outside the repository (the RCAGENT checkout)
        if not tree.exists(tgt):
            return "link to %s: no such file" % target
    else:
        tgt = src
    if anchor and tgt.endswith(".md") and tgt in tree.mdset:
        if anchor.lower() not in tree.anchors(tgt).slugs and anchor not in tree.anchors(tgt).slugs:
            return "link to %s: %s has no anchor #%s" % (target, tgt, anchor)
    return None


def prose(text):
    """(line number, line without code spans and quoted strings, kind)
    outside fenced code.  A code span or a quotation may wrap once."""
    blank = lambda m: re.sub(r"[^\n]", "", m.group(0)) if "\n" in m.group(0) else m.group(1) * 2
    text = re.sub(r"(`)[^`\n]*(?:\n[^`\n]*)?`", blank, text)
    text = re.sub(r"(\")[^\"\n]*(?:\n[^\"\n]*){0,6}\"", blank, text)
    for i, line in unfenced(text):
        s = line.strip()
        kind = "heading" if s.startswith("#") else "table" if s.startswith("|") else "prose"
        yield i, line, kind


def opening(text):
    """The first paragraph after the title, on one line."""
    lines = text.split("\n")
    i = 0
    while i < len(lines) and (not lines[i].strip() or lines[i].startswith("# ")):
        i += 1
    para = []
    while i < len(lines) and lines[i].strip() and not lines[i].startswith("#"):
        para.append(lines[i].strip())
        i += 1
    return " ".join(para)


def opening_flagged(text):
    """Whether an opening does not talk to the reader."""
    op = opening(text)
    return not YOU_RE.search(op) or bool(META_RE.search(op))


def strong_counted(path):
    """The documents whose strong words count: not CLAUDE.md, the history
    files or the plans."""
    return is_reference(path)


def strong_hits(text):
    """(line number, word, line) for every strong word in prose."""
    for i, line, kind in prose(text):
        if kind == "heading":
            continue
        for m in STRONG_RE.finditer(line):
            yield i, m.group(0), line


def has_contents(text):
    head = "\n".join(text.split("\n")[:60])
    return bool(re.search(r"(?im)^(?:#+\s*)?(?:\*\*)?contents\b", head))


def stats(tree):
    """{file: {measure: count}} for the live documents, and the notes."""
    res = collections.OrderedDict()
    notes = []
    for f in tree.md:
        if f.startswith(SKIP_DIRS) or is_archive(f):
            continue
        text = tree.text(f)
        if text is None:
            continue
        c = collections.Counter()
        ref = is_reference(f)
        if f != "CLAUDE.md" and opening_flagged(text):
            c["openings"] = 1
        for _, line, kind in prose(text):
            if kind != "heading":
                c["semicolons"] += len(re.findall(r";", re.sub(r"&[a-z]+;", "", line)))
                if strong_counted(f):
                    c["strong"] += len(STRONG_RE.findall(line))
            if not ref:
                continue
            c["narrative"] += len(NARRATIVE_RE.findall(line))
            c["former"] += len(FORMER_RE.findall(line))
            for h in HASH_RE.findall(line):
                if tree.is_commit(h):
                    c["hashes"] += 1
            c["owner"] += len(OWNER_RE.findall(line))
            if kind == "table":
                for cell in line.strip().strip("|").split("|"):
                    if len(cell.split()) > 100:
                        c["cells"] += 1
        n = text.count("\n")
        c["lines"] = n
        res[f] = {k: v for k, v in c.items() if v}
        if n > 200 and not has_contents(text):
            notes.append("%s: %d lines and no contents list" % (f, n))
    return res, notes


def totals(res):
    t = collections.Counter()
    for c in res.values():
        t.update(c)
    return t


def load_baseline():
    try:
        with open(BASELINE, encoding="utf-8") as fh:
            return json.load(fh)
    except OSError:
        return None


def report(tree, verbose, out=sys.stdout):
    res, notes = stats(tree)
    base = load_baseline()
    t = totals(res)
    warnings = []
    if base is not None:
        bt = totals(base["files"])
        for k in STATS:
            if t[k] > bt[k]:
                warnings.append("%s: %d, the baseline has %d" % (STATS[k], t[k], bt[k]))
            for f, c in res.items():
                was = base["files"].get(f, {}).get(k, 0)
                if c.get(k, 0) > was and (t[k] > bt[k] or verbose):
                    warnings.append("%s: %s %d, the baseline has %d" % (f, STATS[k], c[k], was))
    if verbose:
        keys = list(STATS)
        out.write("%-44s %6s %s\n" % ("file", "lines", " ".join("%10s" % k for k in keys)))
        for f, c in sorted(res.items(), key=lambda fc: -fc[1].get("lines", 0)):
            out.write("%-44s %6d %s\n" % (f, c.get("lines", 0), " ".join("%10d" % c.get(k, 0) for k in keys)))
    out.write("doc-check: %d live documents, %d lines; %s\n" % (
        len(res), t["lines"], ", ".join("%s %d" % (STATS[k], t[k]) for k in STATS)))
    for n in notes:
        warnings.append(n)
    return res, warnings


def census_tokens(text):
    """The numbers, dates and code spans of one document."""
    toks = set()
    body = []
    fence = False
    for line in text.split("\n"):
        if line.lstrip().startswith("```"):
            fence = not fence
            body.append("")
            continue
        body.append("" if fence else line)
    flat = re.sub(r"\s+", " ", re.sub(r"\n\s*(?:>\s*)?", " ", "\n".join(body)))
    for s in SPAN_RE.findall(flat):
        s = s.strip()
        if s:
            toks.add("`%s`" % s)
    for d in CENSUS_DATE_RE.findall(text):
        toks.add(d)
    plain = CENSUS_DATE_RE.sub(" ", text)
    for n, u in CENSUS_UNIT_RE.findall(plain):
        toks.add("%s %s" % (n, u))
    for h in CENSUS_HEX_RE.findall(plain):
        toks.add(h.lower())
    for n in CENSUS_NUM_RE.findall(plain):
        if sum(ch.isdigit() for ch in n) >= 3:
            toks.add(n.replace(",", ""))
    return toks


def census(root, rev_a, rev_b, ledgers, out=sys.stdout):
    old = Tree(root, rev_a)
    new = Tree(root, rev_b)
    changed = [f for f in old.md if not f.startswith("ref/") and old.text(f) != (new.text(f) if f in new.fileset else None)]
    lost = collections.OrderedDict()
    for f in changed:
        a = census_tokens(old.text(f) or "")
        b = census_tokens(new.text(f) or "") if f in new.fileset else set()
        if a - b:
            lost[f] = a - b
    if not lost:
        out.write("census: %d documents changed, nothing left them\n" % len(changed))
        return 0
    whole = []
    for f in new.files:
        if f.startswith("ref/"):
            continue
        t = new.text(f)
        if t:
            whole.append(t)
    for path in ledgers:
        with open(path, encoding="utf-8") as fh:
            whole.append(fh.read())
    whole = "\n".join(whole)
    flat = re.sub(r"\s+", " ", whole)
    flat_nc = re.sub(r"[`*]", "", flat)
    have = census_tokens(whole)
    missing = 0
    total = 0
    for f, toks in lost.items():
        for tok in sorted(toks):
            total += 1
            if tok in have:
                continue
            if tok.startswith("`") and (tok[1:-1] in flat or tok[1:-1] in flat_nc):
                continue
            if not tok.startswith("`") and re.search(r"(?<![\w.])" + re.escape(tok) + r"(?![\w])", flat):
                continue
            missing += 1
            out.write("census: %s lost %s\n" % (f, tok))
    out.write("census: %d documents changed, %d numbers and code spans left one, %d are nowhere in the tree or a ledger\n"
              % (len(changed), total, missing))
    return 1 if missing else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description="links, citations and wording counts of the documentation")
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(HERE)))
    ap.add_argument("--stats", action="store_true", help="the wording counts per file")
    ap.add_argument("--update-baseline", action="store_true", help="write the counts to the baseline file")
    ap.add_argument("--hits", nargs="+", metavar="FILE", help="each strong word of these files with its line")
    ap.add_argument("--census", nargs="+", metavar="REV", help="what the documents lose between two revisions")
    ap.add_argument("--ledger", nargs="*", default=[], help="files that account for removed numbers")
    args = ap.parse_args(argv)

    if args.hits:
        for path in args.hits:
            with open(os.path.join(args.root, path), encoding="utf-8") as fh:
                text = fh.read()
            n = 0
            for i, word, line in strong_hits(text):
                n += 1
                print("%s:%d: %s: %s" % (path, i, word, line.strip()))
            print("%s: %d strong words%s" % (path, n, ", the opening does not talk to you"
                                             if path != "CLAUDE.md" and opening_flagged(text) else ""))
        return 0

    if args.census:
        return census(args.root, args.census[0], args.census[1] if len(args.census) > 1 else None, args.ledger)

    tree = Tree(args.root)
    errors, plan_cites = check(tree)
    for e in errors:
        print("doc-check: error: %s" % e)
    res, warnings = report(tree, args.stats)
    base = load_baseline()
    if base is not None and plan_cites > base.get("archived_plan_citations_in_code", plan_cites):
        warnings.append("%d citations of archived plans in code, the baseline has %d: cite the design "
                        "document the fact was folded into" % (plan_cites, base["archived_plan_citations_in_code"]))
    for w in warnings:
        print("doc-check: warning: %s" % w)
    if args.update_baseline:
        with open(BASELINE, "w", encoding="utf-8") as fh:
            files = {f: {k: v for k, v in c.items() if k in STATS} for f, c in res.items()}
            json.dump({"archived_plan_citations_in_code": plan_cites,
                       "files": {f: c for f, c in files.items() if c}}, fh, indent=1, sort_keys=True)
            fh.write("\n")
        print("doc-check: baseline written")
    print("doc-check: %s" % ("%d errors" % len(errors) if errors else "links and citations resolve"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
