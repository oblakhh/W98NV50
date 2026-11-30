#!/bin/sh
# SPDX-License-Identifier: MIT
# glrun.sh NAME [ARGS...] - run an OpenGL test program of the current build
# in the running VM without a restart (the dev loop of phase 8's present
# path; cycle.sh + runtest.sh stay the way a gate is run).
#
# Waits up to 90 s for rcagent to answer (it starts a little after the
# display driver, so right after cycle.sh too), copies
# build/win98/gl32/nv50gl.dll to C:\WINDOWS\SYSTEM (possible while no
# process has it loaded: OPENGL32.DLL loads it per process and frees it at
# the process's end) and build/win98/NAME/NAME.exe to C:\GLT, starts it
# through rcagent (not through COMMAND.COM) and waits for it (GLRUN_TIMEOUT
# seconds, default 300), then saves every debugcon line since the start to
# $OUT/NAME[-ARGS].log and prints runtest.sh's line:
#   NAME ARGS: <n> lines, <f> failure(s), <x> FAULT line(s): <the done line>
# GLRUN_NOWAIT=1 starts the program and returns at once (gldemo; the log is
# not saved). Exit as runtest.sh: 0 done line with 0 failures and no FAULT
# line, 1 failures or FAULT lines, 2 no done line.
. "$(dirname "$0")/vm.conf"
cd "$REPO" || exit 2
[ $# -ge 1 ] || { echo "usage: $0 NAME [ARGS...]" >&2; exit 2; }
R="python3 tools/remote/rcremote.py --host 127.0.0.1 --port $AGENT_PORT --timeout 30"
N=$1; shift
TAG=$N; [ $# -gt 0 ] && TAG=$N-$(echo "$*" | tr ' /\\:' '____')
mkdir -p "$OUT"
L=$OUT/$TAG.log
# the agent starts a little after the display driver (right after cycle.sh)
i=0; until $R ping >/dev/null 2>&1; do i=$((i+1)); [ $i -ge 30 ] && { echo "glrun.sh: no rcagent on port $AGENT_PORT"; exit 2; }; sleep 3; done
$R mkdir 'C:\GLT' >/dev/null 2>&1
$R put build/win98/gl32/nv50gl.dll 'C:\WINDOWS\SYSTEM\nv50gl.dll' >/dev/null || { echo "glrun.sh: nv50gl.dll not copied (loaded by a running program?)"; exit 2; }
$R put "build/win98/$N/$N.exe" "C:\\GLT\\$N.exe" >/dev/null || { echo "glrun.sh: $N.exe not copied"; exit 2; }
B=$(wc -l < "$DEBUGCON")
if [ -n "$GLRUN_NOWAIT" ]; then
  $R run "C:\\GLT\\$N.exe" "$@"
  exit $?
fi
$R run --wait --timeout "${GLRUN_TIMEOUT:-300}" "C:\\GLT\\$N.exe" "$@" >/dev/null 2>&1
sleep 1
tail -n +$((B+1)) "$DEBUGCON" > "$L"
lines=$(grep -a -c "^$N: " "$L")
done_line=$(grep -a -E "^$N: done[:,]" "$L" | tail -1)
fails=$(echo "$done_line" | sed -n 's/.*done[:,] *\([0-9][0-9]*\) failure.*/\1/p')
faults=$(grep -a -c -E 'nv50hal: FAULT|^gl: FAULT' "$L")
if [ -z "$done_line" ]; then
  echo "$N $*: $lines lines, NO DONE LINE ($L)"
  exit 2
fi
echo "$N $*: $lines lines, ${fails:-?} failure(s), $faults FAULT line(s): $done_line"
[ "${fails:-1}" = 0 ] && [ "$faults" = 0 ]
