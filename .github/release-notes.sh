#!/bin/sh
# SPDX-License-Identifier: MIT
# release-notes.sh VERSION - the text of RELEASE-NOTES.md's section
# "## W98NV50 VERSION" (a date may follow after a space), up to the next
# "## " heading, without the heading and the blank lines around it: the
# description of the GitHub release (release.yaml). Exits 1 with a
# message on stderr when the section is missing or empty.
set -eu
[ $# -eq 1 ] || { echo "usage: release-notes.sh VERSION" >&2; exit 2; }
cd "$(dirname "$0")/.."
awk -v h="## W98NV50 $1" '
  /^## / { p = (index($0, h) == 1 && (length($0) == length(h) || substr($0, length(h) + 1, 1) == " ")); next }
  p { lines[++n] = $0 }
  END {
    s = 1; while (s <= n && lines[s] == "") s++
    e = n; while (e >= s && lines[e] == "") e--
    for (i = s; i <= e; i++) print lines[i]
    if (e < s) exit 1
  }' RELEASE-NOTES.md || {
  echo "RELEASE-NOTES.md has no section \"## W98NV50 $1\" with text in it" >&2
  exit 1
}
