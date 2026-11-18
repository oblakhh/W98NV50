#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""nvapeek2dump.py - convert envytools nvapeek output to `nv50tool dump` format.

    nvapeek2dump.py convert RAW > dump.txt
    nvapeek2dump.py selftest

RAW is what tools/linux/nouveau-dump.sh writes: for each range a line
"# NAME START LEN" (hex), followed by the output of `nvapeek START LEN`.
nvapeek prints one line per 16 bytes, "%08x: v0 v1 v2 v3", prints "..."
once for a run of rows that are all zero, and prints a register it could
not read as its error character repeated (e.g. "????????"). The output is
nv50tool's cmd_dump format (tools/linux/nv50tool.c): a "# nv50tool dump,
boot0 %08x" header, then per range "# NAME" and one "%06x %08x" line per
register, so the two can be diffed line by line. Unreadable registers keep
nvapeek's error string in place of the value, so a diff shows them.
"""
import sys

ROW = 16


def parse(text):
    """Return [(name, start, length, {addr: value-string})]."""
    ranges = []
    cur = None
    for lineno, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        if line.startswith('#'):
            f = line[1:].split()
            if len(f) != 3:
                raise ValueError('line %d: expected "# NAME START LEN": %r' % (lineno, line))
            cur = (f[0], int(f[1], 16), int(f[2], 16), {})
            ranges.append(cur)
            continue
        if cur is None:
            raise ValueError('line %d: data before the first range header' % lineno)
        if line == '...':
            continue
        addr, sep, rest = line.partition(':')
        if not sep:
            raise ValueError('line %d: not an nvapeek row: %r' % (lineno, line))
        a = int(addr, 16)
        if a % ROW or not (cur[1] <= a < cur[1] + cur[2]):
            raise ValueError('line %d: row %08x outside or misaligned in %s' % (lineno, a, cur[0]))
        for i, v in enumerate(rest.split()):
            if len(v) != 8:
                raise ValueError('line %d: value %r is not 32-bit' % (lineno, v))
            cur[3][a + 4 * i] = v.lower()
    return ranges


def convert(text):
    ranges = parse(text)
    boot0 = None
    for name, start, length, vals in ranges:
        if start == 0:
            boot0 = vals.get(0, '00000000')
    if boot0 is None:
        raise ValueError('no range starts at 0, so there is no BOOT0 for the header')
    out = ['# nv50tool dump, boot0 %s' % boot0]
    for name, start, length, vals in ranges:
        out.append('# %s' % name)
        for a in range(start, start + length, 4):
            out.append('%06x %s' % (a, vals.get(a, '00000000')))
    return '\n'.join(out) + '\n'


SAMPLE = """\
# PMC 0 40
00000000: 092a80a2 00000000 00000000 00000000
...
00000020: 00000000 ???????? 00000000 0000001f
# PFB 100200 10
00100200: 00000000 00000000 00000000 40000000
"""

EXPECT = """\
# nv50tool dump, boot0 092a80a2
# PMC
000000 092a80a2
000004 00000000
000008 00000000
00000c 00000000
000010 00000000
000014 00000000
000018 00000000
00001c 00000000
000020 00000000
000024 ????????
000028 00000000
00002c 0000001f
000030 00000000
000034 00000000
000038 00000000
00003c 00000000
# PFB
100200 00000000
100204 00000000
100208 00000000
10020c 40000000
"""


def selftest():
    got = convert(SAMPLE)
    if got != EXPECT:
        sys.stderr.write('nvapeek2dump selftest FAILED\n--- got\n%s--- expected\n%s' % (got, EXPECT))
        return 1
    for bad in ('00000000: 1 2 3 4\n', '# PMC 0 10\n00000004: 00000000\n', '# X 0\n'):
        try:
            parse(bad if bad.startswith('#') else '# PMC 0 10\n' + bad)
        except ValueError:
            continue
        sys.stderr.write('nvapeek2dump selftest FAILED: accepted %r\n' % bad)
        return 1
    print('nvapeek2dump selftest: ok')
    return 0


def main(argv):
    if len(argv) == 2 and argv[1] == 'selftest':
        return selftest()
    if len(argv) == 3 and argv[1] == 'convert':
        with open(argv[2]) as f:
            sys.stdout.write(convert(f.read()))
        return 0
    sys.stderr.write(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv))
