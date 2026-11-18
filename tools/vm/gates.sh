#!/bin/sh
# SPDX-License-Identifier: MIT
# gates.sh [--hal] - the VM gates every driver change must pass
# (docs/testing.md): ddtest, d3dtest, d3dtest legacy, d3d8test, d3d8test
# fsaa, gammatest, each through runtest.sh. --hal adds item 11's HAL tests
# (haltest stress 60, sb, abandon same). One line per program on stdout and
# into $OUT/gates.txt; exit 1 when any program had a failure, a FAULT line or
# no done line. Line counts on record (2026-11-15): 273, 296, 109, 352, 144,
# 176. Takes about 15 minutes; the desktop must have focus.
. "$(dirname "$0")/vm.conf"
mkdir -p "$OUT"
G=$OUT/gates.txt
: > "$G"
rc=0
g() {
  line=$(sh "$REPO/tools/vm/runtest.sh" "$@") || rc=1
  echo "$line" | tee -a "$G"
}
g ddtest
g d3dtest
g d3dtest legacy
g d3d8test
g d3d8test fsaa
g gammatest
if [ "${1:-}" = --hal ]; then
  g haltest stress 60
  g haltest sb
  g haltest abandon same
fi
[ $rc = 0 ] && echo "gates: all passed" | tee -a "$G" || echo "gates: FAILED (see $OUT)" | tee -a "$G"
exit $rc
