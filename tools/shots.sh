#!/bin/bash
# The README's pictures, drawn anew into docs/screenshots. tools/shots.sh scan [seconds]: instead a sheet of candidates
# for each, one every so many seconds (its file name says when, in tenths), to choose new times for tools/shots.c from.
# Needs a C compiler, ffmpeg and ImageMagick.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd); root=$(cd "$here/../.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work"/root/run/display "$work"/root/log "$work"/out
mac=(); [ "$(uname)" = Darwin ] && mac=(-D_DARWIN_C_SOURCE -Dst_mtim=st_mtimespec)
bf="$here/betaflight"
cc -O2 -w -std=gnu11 -D_GNU_SOURCE ${mac[@]+"${mac[@]}"} -DTG_HOST -I"$root/device/sdk" -I"$root/device/runtime/common" -I"$root/device/lib/ui" \
  -I"$here/gen" -I"$bf/port" -I"$bf/src/main" -I"$bf/src/platform/SIMULATOR" \
  "$here/tools/shots.c" $(ls "$here"/src/*.c | grep -v /main.c) "$bf/fc.c" "$bf"/src/main/{common,config,fc,flight,pg}/*.c \
  "$bf"/src/main/drivers/accgyro/*.c "$bf"/src/main/sensors/{boardalignment,gyro,gyro_init}.c \
  "$root"/device/lib/ui/{ui,draw}.c "$root/device/runtime/common/tgc.c" -lm -lpthread -o "$work/shots"
every=; [ "${1:-}" = scan ] && every=${2:-3}
TG_ROOT="$work/root" TG_RUN_ROOT="$work/root/run" TG_UI_FONTS="$root/device/lib/ui/font" "$work/shots" "$work/out" $every
cd "$work/out"
for f in *.nv12; do
  size=1280:720; [ -n "$every" ] && size=480:270
  ffmpeg -nostdin -v error -y -f rawvideo -pix_fmt nv12 -s 1920x1080 -colorspace bt709 -color_range tv -i "$f" \
    -vf "scale=$size:in_color_matrix=bt709:in_range=tv:out_range=pc:flags=lanczos,format=rgb24" -frames:v 1 "${f%.nv12}.png" &
  while [ "$(jobs -rp | wc -l)" -ge 8 ]; do sleep 0.02; done
done; wait
if [ -n "$every" ]; then
  to="$root/out/flightsim-shots"; mkdir -p "$to"
  for g in $(ls ./*.png | sed 's/-[0-9]*\.png//' | sort -u); do montage -label '%t' "$g"-*.png -tile 4x -geometry +4+4 "$to/${g#./}.jpg"; done
  echo "$to"
else
  for f in *.png; do magick "$f" -quality 86 -strip "$here/docs/screenshots/${f%.png}.jpg"; done
  ls -la "$here/docs/screenshots"
fi
