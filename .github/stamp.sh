#!/bin/sh
# SPDX-License-Identifier: MIT
# stamp.sh release|snapshot - puts the build's date into the files of a
# checkout before its kit is built (build.yaml, docs/build.md "Snapshots"
# and "Releases"). Not for a working copy: it changes tracked files.
#
# The date is that of the last commit, the merge that started the build,
# so the same commit gives the same kit.
#
#   release   the INF's DriverVer and the release notes' heading get the date
#   snapshot  the same, and the version becomes X.Y.Z-snapshot-YYYYMMDD-HHMM
#
# Prints the version.
set -eu
[ $# -eq 1 ] || { echo "usage: stamp.sh release|snapshot" >&2; exit 2; }
cd "$(dirname "$0")/.."
at() { git log -1 --format=%cd --date=format:"$1"; }
H=core/include/nv50core/version.h
V=$(sed -n 's/^#define W98NV50_VERSION_STR *"\([^"]*\)".*/\1/p' $H)
[ -n "$V" ] || { echo "stamp.sh: no W98NV50_VERSION_STR in $H" >&2; exit 1; }
case $1 in
  release)  NEW=$V; NOTE=$(at %Y-%m-%d) ;;
  snapshot) NEW=$V-snapshot-$(at %Y%m%d-%H%M); NOTE="snapshot of $(at '%Y-%m-%d %H:%M')" ;;
  *) echo "stamp.sh: $1: release or snapshot" >&2; exit 2 ;;
esac
sed -i "s/^\(#define W98NV50_VERSION_STR *\)\"[^\"]*\"/\1\"$NEW\"/" $H
sed -i "s|^DriverVer=[0-9/]*,|DriverVer=$(at %m/%d/%Y),|" drv16/nv50.inf
sed -i "s/^## W98NV50 $(printf %s "$V" | sed 's/\./\\./g')\$/& ($NOTE)/" RELEASE-NOTES.md
echo "$NEW"
