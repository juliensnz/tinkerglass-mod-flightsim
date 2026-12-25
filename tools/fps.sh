#!/bin/bash
# Frame rates on the goggles, some 10 s for each of the arguments: "<course> <game>", counted from 0 as in
# src/courses.h and main.c (games: race, shooter, landing, car chase, free flight). The autopilot flies, always with the
# simple model. With --radio a radio played on the goggles (tools/radio.c) flies, with the model that is set or, as a
# third number, 0 Betaflight, 1 simple. What was chosen before is put back at the end.
set -euo pipefail
. "$(dirname "$0")/env.sh"; cd "$root"
radio=; [ "${1:-}" = --radio ] && { radio=/data/local/tmp/flightsim-radio; shift; }
[ $# -gt 0 ] || { sed -n '2,6p' "$0"; exit 2; }
keep=/data/local/tmp/flightsim-keep
adb shell "mkdir -p $keep && cp -p $data/last-race $data/last-game $keep/ 2>/dev/null; cp -p $conf $keep/conf 2>/dev/null; true"
back() {
  adb shell "for f in last-race last-game; do [ -f $keep/\$f ] && cat $keep/\$f > $data/\$f; done
    [ -f $keep/conf ] && cat $keep/conf > $conf
    rm -f $keep/last-race $keep/last-game $keep/conf /data/local/tmp/flightsim-radio; rmdir $keep"
}
trap back EXIT
if [ -n "$radio" ]; then
  bin=$(mktemp); "$(ndk_cc)" -O2 -Wall "$here/tools/radio.c" -o "$bin" -lm
  adb push "$bin" "$radio" >/dev/null 2>&1; rm "$bin"; adb shell chmod 755 "$radio"
fi
since=$(adb shell 'date -u +%H:%M:%S' | tr -d '\r')
for one in "$@"; do
  read -r course game model <<<"$one"
  adb shell "echo $course > $data/last-race; echo ${game:-0} > $data/last-game"
  if [ -n "$radio" ]; then
    case ${model:-} in 0) ./tg config flightsim model=Betaflight ;; 1) ./tg config flightsim model=Simple ;; esac >/dev/null 2>&1
    adb shell "$radio 11" &
  fi
  ./tg dev open flightsim >/dev/null 2>&1; sleep 9; ./tg dev key BACK >/dev/null 2>&1; wait; sleep 1
done
./tg logs --mod=flightsim 2>&1 | awk -v n="$since" 'substr($1,12,8)>=n' | grep -E "fps|flight model| [EW] flightsim" | cut -c12-190
