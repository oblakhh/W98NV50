#!/bin/sh
# SPDX-License-Identifier: MIT
# runtest.sh NAME [ARGS...] - run a test program of the package in the VM.
#
# Starts D:\BENCH\NAME.EXE ARGS through Start > Run (HMP keys: the desktop
# must have focus), waits for the program's "NAME: done" line in the
# debugcon log (RUNTEST_TIMEOUT seconds, default 900), saves every debugcon
# line since the start to $OUT/NAME[-ARGS].log and prints one line:
#   NAME ARGS: <n> lines, <f> failure(s), <x> FAULT line(s): <the done line>
# <f> is the count the program's done line reports ("done: 3 failure(s)" or
# "done, 3 failure(s)"); FAULT lines are the HAL's caught faults (item 12)
# and the OpenGL ICD's logged ones (gl32/icd.c), which fail a gate run too. Exit 0: done line, 0 failures, no FAULT line;
# 1: failures or FAULT lines; 2: no done line within the timeout.
. "$(dirname "$0")/vm.conf"
[ $# -ge 1 ] || { echo "usage: $0 NAME [ARGS...]" >&2; exit 2; }
V="python3 $REPO/tools/vm/vmctl.py"
N=$1; shift; U=$(echo "$N" | tr a-z A-Z)
TAG=$N; [ $# -gt 0 ] && TAG=$N-$(echo "$*" | tr ' /\\:' '____')
mkdir -p "$OUT"
L=$OUT/$TAG.log
B=$(wc -l < "$DEBUGCON")
$V keys ctrl-esc; sleep 2; $V keys r; sleep 3
$V type "D:\\\\BENCH\\\\$U.EXE $*"; sleep 1; $V keys delete; sleep 0.5; $V keys ret
timeout "${RUNTEST_TIMEOUT:-900}" sh -c \
  "until tail -n +$((B+1)) '$DEBUGCON' | grep -a -q -E '^$N: done[:,]'; do sleep 5; done"
got=$?
tail -n +$((B+1)) "$DEBUGCON" > "$L"
lines=$(grep -a -c "^$N: " "$L")
done_line=$(grep -a -E "^$N: done[:,]" "$L" | tail -1)
fails=$(echo "$done_line" | sed -n 's/.*done[:,] *\([0-9][0-9]*\) failure.*/\1/p')
faults=$(grep -a -c -E 'nv50hal: FAULT|^gl: FAULT' "$L")
if [ $got -ne 0 ]; then
  echo "$N $*: $lines lines, NO DONE LINE within ${RUNTEST_TIMEOUT:-900} s ($L)"
  exit 2
fi
echo "$N $*: $lines lines, ${fails:-?} failure(s), $faults FAULT line(s): $done_line"
[ "${fails:-1}" = 0 ] && [ "$faults" = 0 ]
