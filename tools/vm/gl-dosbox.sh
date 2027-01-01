#!/bin/sh
# SPDX-License-Identifier: MIT
# gl-dosbox.sh [N] - a full-screen DOS box while an OpenGL program draws
# (docs/history/plans/opengl-plan.md 4.6 "DOS boxes", gate 8.2): gldemo runs in
# a window and keeps swapping (its `always`), an MS-DOS Prompt is opened and
# switched N times (default 3) between full screen and window with
# Alt+Enter, then closed. Checked in the logs:
#   - every time the display goes to the DOS box nv50gl.dll says so
#     ("screen generation ...: not Windows'");
#   - every time it comes back the copies go on ("...: Windows'") and the
#     line's count of dropped frames has grown;
#   - gldemo, in front again at the end, finds its picture on the screen
#     (its "ok" lines) and ends with 0 failures; no FAULT line, no failed
#     mode set, no [E] line.
# One line a switch, the summary in $OUT/gl-dosbox.txt, the debugcon and
# serial lines of the run in $OUT/gl-dosbox.debugcon / .serial. Exit 1 on
# a failed check. Keys go through rcinput.vxd as in dosbox-rt.sh; the
# prompt is started through rcagent (the VM's video BIOS fault,
# docs/environment.md 5.7: romguard.py must be running, which
# run-win98.sh sees to; nothing here holds the monitor socket).
# GLDOSBOX_PICTURE=1: a capture of the card's output (capshot.py, through
# capd) at each step into $OUT/gl-dosbox-LABEL.png: gl (gldemo before the
# prompt), open, each switch, after (gldemo in front again); a capture
# without a picture is reported, not judged.
# On the VBE path (NativeDisplay=0) the VBIOS brings back 800x600 at most
# after a DOS box (docs/hw/display.md "Mode sets"): run it on an 800x600
# desktop with GLDOSBOX_WINDOW="300x200 at=300,250".
. "$(dirname "$0")/vm.conf"
cd "$REPO" || exit 1
N=${1:-3}
R="python3 tools/remote/rcremote.py --host 127.0.0.1 --port $AGENT_PORT --timeout 20"
mkdir -p "$OUT"
T=$OUT/gl-dosbox.txt
: > "$T"
rc=0
PIC=${GLDOSBOX_PICTURE:-0}
shot() {    # shot LABEL: a capture with a picture, retried for 20 s
  [ "$PIC" = 1 ] || return 0
  i=0
  while [ $i -lt 10 ]; do
    python3 tools/vm/capshot.py "$OUT/gl-dosbox-$1.png" >/dev/null 2>&1 && return 0
    sleep 2; i=$((i+1))
  done
  echo "$1: capture: no signal" | tee -a "$T"
}
pgrep -f romguard.py >/dev/null || echo "gl-dosbox.sh: romguard.py is not running: the second Alt+Enter may fault (docs/environment.md 4.5)" | tee -a "$T"
D0=$(wc -l < "$DEBUGCON"); S0=$(wc -l < "$SERIAL")
GLRUN_NOWAIT=1 tools/vm/glrun.sh gldemo always interval=0 ${GLDOSBOX_WINDOW:-400x300 at=560,400} secs=$((40 + N * 24 + PIC * (8 + N * 4))) >/dev/null || { echo "gl-dosbox.sh: gldemo did not start"; exit 1; }
sleep 4
shot gl
count() { tail -n +$(($1+1)) "$DEBUGCON" | grep -a -c "$2"; }
state() {   # state LABEL DEBUGCON-LINE-BEFORE: what the driver logged since
  lost=$(count "$2" "gl: window .*: screen generation .*: not Windows'")
  back=$(count "$2" "gl: window .*: screen generation .*: Windows'")
  drop=$(tail -n +$(($2+1)) "$DEBUGCON" | grep -a "gl: window .*: screen generation .*: Windows'" | tail -1 |
         sed -n 's/.* \([0-9][0-9]*\) dropped so far.*/\1/p')
  echo "$1: not Windows' $lost, Windows' again $back${drop:+, $drop frames dropped so far}" | tee -a "$T"
}
D=$(wc -l < "$DEBUGCON")
$R run command.com >/dev/null || { echo "gl-dosbox.sh: rcagent did not start command.com"; exit 1; }
sleep 8
$R type --vxd 'echo start\n' >/dev/null 2>&1; sleep 1
state open "$D"
shot open
full=$(count "$D" "^SwitchToBgnd")       # 1: the prompt opened full screen (Windows remembers)
dropped=0
for k in $(seq 1 "$N"); do
  for half in a b; do
    D=$(wc -l < "$DEBUGCON")
    $R keys --vxd alt-ret >/dev/null 2>&1
    sleep 9
    $R type --vxd "echo switch $k$half\n" >/dev/null 2>&1; sleep 1
    state "$k$half" "$D"
    shot "$k$half"
    if [ "$full" = 0 ]; then    # this switch went to full screen
      [ "$lost" -ge 1 ] || { echo "  FAILED: the driver did not see the display go" | tee -a "$T"; rc=1; }
      full=1
    else
      [ "$back" -ge 1 ] && [ "${drop:-0}" -gt "$dropped" ] || { echo "  FAILED: the copies did not come back, or no frame was dropped under the DOS box" | tee -a "$T"; rc=1; }
      dropped=${drop:-0}
      full=0
    fi
  done
done
D=$(wc -l < "$DEBUGCON")
$R type --vxd 'exit\n' >/dev/null 2>&1; sleep 10
$R focus gldemo >/dev/null 2>&1; sleep 5
ok=$(count "$D" "^gldemo: ok")
shot after
$R keys esc >/dev/null 2>&1; sleep 3
tail -n +$((D0+1)) "$DEBUGCON" > "$OUT/gl-dosbox.debugcon"
tail -n +$((S0+1)) "$SERIAL" > "$OUT/gl-dosbox.serial"
done_line=$(grep -a '^gldemo: done' "$OUT/gl-dosbox.debugcon" | tail -1)
fails=$(echo "$done_line" | sed -n 's/.*done: *\([0-9][0-9]*\) failure.*/\1/p')
faults=$(grep -a -c -E 'nv50hal: FAULT|^gl: FAULT' "$OUT/gl-dosbox.debugcon")
sets=$(grep -a 'ioctl: MODE_SET -> ' "$OUT/gl-dosbox.serial" | sed 's/.*MODE_SET -> \([0-9]*\).*/\1/' | tr '\n' ' ')
err=$(grep -a -c '^\[E\]' "$OUT/gl-dosbox.serial")
stats=$(grep -a 'gl: window .* swaps and' "$OUT/gl-dosbox.debugcon" | tail -1)
echo "after exit: gldemo in front, $ok ok line(s); ${done_line:-no done line}; FAULT lines $faults; MODE_SET -> ${sets:-none}; [E] lines $err" | tee -a "$T"
echo "$stats" | tee -a "$T"
[ "$ok" -ge 2 ] && [ "${fails:-1}" = 0 ] && [ "$faults" = 0 ] && [ "$err" = 0 ] || rc=1
for r in $sets; do [ "$r" = 0 ] || rc=1; done
[ $rc = 0 ] && echo "gl-dosbox: passed" | tee -a "$T" || echo "gl-dosbox: FAILED (logs in $OUT)" | tee -a "$T"
exit $rc
