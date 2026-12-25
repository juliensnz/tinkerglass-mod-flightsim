#!/bin/bash
# The README's pictures, drawn anew into docs/screenshots. tools/shots.sh scan [seconds]: instead a sheet of candidates
# for each, one every so many seconds (its file name says when, in tenths), to choose new times for tools/shots.c from.
# Needs a C compiler, ffmpeg and ImageMagick.
set -euo pipefail
. "$(dirname "$0")/draw.sh"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work"/root/run/display "$work"/root/log "$work"/out
host_cc "$here/tools/shots.c" "$work/shots"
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
