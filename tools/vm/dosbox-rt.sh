#!/bin/sh
# SPDX-License-Identifier: MIT
# dosbox-rt.sh [N] - DOS box check: open an MS-DOS Prompt, switch it N times
# (default 5) between full screen and window with Alt+Enter, type a line in
# each state, then `exit` it, and check after every switch that the card
# sends a picture and that every mode set nv50.drv asked for succeeded.
#
# Windows remembers whether the prompt last ran full screen, so the first
# switch can go either way; each switch is checked the same. Per switch, one
# line: the capture's state (picture / NO SIGNAL), MODE_SET results, retries
# ("one more try") and [E] lines in the VxD's COM1 log since the switch.
# Captures and the summary (dosbox-rt.txt) go to $OUT. Exit 1 when a switch
# ended without a picture or a mode set failed. A return to the desktop takes
# about 9 s in the VM (docs/environment.md 5.7); the capture is retried for
# up to 30 s. Needs nvagent (AGENT_PORT) and nvinput.vxd for the keys
# (nvremote --vxd: the only input path that reaches a full-screen DOS box).
# DOSBOX_PICTURE=0: no capture is taken (a card with no screen connected);
# the mode sets, the mini-VDD's release (docs/history/plans/minivdd-plan.md)
# and the [E] lines are the check then.
. "$(dirname "$0")/vm.conf"
cd "$REPO" || exit 1
N=${1:-5}
R="python3 tools/remote/nvremote.py --host 127.0.0.1 --port $AGENT_PORT --timeout 8"
mkdir -p "$OUT"
T=$OUT/dosbox-rt.txt
: > "$T"
rc=0
shot() {    # shot FILE: a capture with a picture, retried for 30 s
  i=0
  while [ $i -lt 15 ]; do
    python3 tools/vm/capshot.py "$1" >/dev/null 2>&1 && { echo picture; return 0; }
    sleep 2; i=$((i+1))
  done
  echo "NO SIGNAL"; return 1
}
check() {   # check LABEL SERIAL-LINE-BEFORE
  if [ "${DOSBOX_PICTURE:-1}" = 0 ]; then pic="no capture"; sleep 3; else pic=$(shot "$OUT/dosbox-rt-$1.png") || rc=1; fi
  S=$(tail -n +$(($2+1)) "$SERIAL")
  res=$(echo "$S" | grep -a 'ioctl: MODE_SET -> ' | sed 's/.*MODE_SET -> \([0-9]*\).*/\1/' | tr '\n' ' ')
  retry=$(echo "$S" | grep -a -c 'one more try')
  err=$(echo "$S" | grep -a -c '^\[E\]')
  mv=$(echo "$S" | grep -a -c 'minivdd: PRE_HIRES_TO_VGA: display released')
  for r in $res; do [ "$r" = 0 ] || rc=1; done
  [ "$err" = 0 ] || rc=1
  echo "$1: $pic; MODE_SET -> ${res:-none}; retries $retry; [E] lines $err; released by the mini-VDD $mv" | tee -a "$T"
}
L=$(wc -l < "$SERIAL")
$R run command.com >/dev/null || { echo "dosbox-rt.sh: nvagent did not start command.com"; exit 1; }
sleep 6
$R type --vxd 'echo start\n' >/dev/null 2>&1; sleep 1
check open "$L"
for k in $(seq 1 "$N"); do
  for half in a b; do
    L=$(wc -l < "$SERIAL")
    $R keys --vxd alt-ret >/dev/null 2>&1
    sleep 4
    $R type --vxd "echo switch $k$half\n" >/dev/null 2>&1; sleep 1
    check "$k$half" "$L"
  done
done
L=$(wc -l < "$SERIAL")
$R type --vxd 'exit\n' >/dev/null 2>&1; sleep 10
check exit "$L"
[ $rc = 0 ] && echo "dosbox-rt: passed" | tee -a "$T" || echo "dosbox-rt: FAILED (captures in $OUT)" | tee -a "$T"
exit $rc
