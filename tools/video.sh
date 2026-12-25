#!/bin/bash
# The demo video, recorded anew into the checkout's out/flightsim-video.mp4: some 70 seconds, with sound, all of it computed.
#   tools/video.sh                      the whole of it
#   tools/video.sh shot <from> [<to>]   only those of the storyboard's shots, counted from 0, into out/flightsim-shot.mp4
#   tools/video.sh scan [seconds [game]]    sheets of what each course and game (race, shooter, landing, chase, free) shows
#                                       when, one picture every so many seconds, into out/flightsim-video-scan: to choose the times in tools/video.c from
#   tools/video.sh dry [<from> [<to>]]  no video, only how calmly each shot is flown, in a few seconds
# Needs a C compiler, ffmpeg and ImageMagick.
set -euo pipefail
. "$(dirname "$0")/draw.sh"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work"/root/run/display "$work"/root/log "$work"/words "$root/out"
export TG_ROOT="$work/root" TG_RUN_ROOT="$work/root/run" TG_UI_FONTS="$root/device/lib/ui/font"
host_cc "$here/tools/video.c" "$work/video"
raw=(-f rawvideo -pix_fmt nv12 -s 1920x1080 -r 60 -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv)

if [ "${1:-}" = scan ]; then
  every=${2:-2}; to="$root/out/flightsim-video-scan"; mkdir -p "$to"
  races=(meadow crossover downtown canyon slalom towers foundry); modes=(race shooter landing chase free)
  sheet() {
    local d="$work/${modes[$1]}-${races[$2]}" i=0 f; mkdir "$d"
    "$work/video" scan "$2" "$1" "$every" 60 | ffmpeg -nostdin -v error "${raw[@]}" -i - -vf scale=480:270 "$d/%03d.png"
    for f in "$d"/*.png; do i=$((i + 1)); mv "$f" "$d/$(awk "BEGIN { printf \"%05.1f\", $i * $every }").png"; done
    magick montage -label '%t s' "$d"/*.png -tile 5x -geometry +4+4 "$to/${modes[$1]}-${races[$2]}.jpg"
  }
  for m in "${!modes[@]}"; do for r in "${!races[@]}"; do
    [ -n "${3:-}" ] && [ "$3" != "${modes[$m]}" ] && continue
    sheet "$m" "$r" & while [ "$(jobs -rp | wc -l)" -ge 5 ]; do sleep 0.05; done
  done; done; wait
  echo "$to"; exit
fi

# the words: white with a dark shadow, leaning, in the app's own typeface
bold="$TG_UI_FONTS/AtkinsonHyperlegible-Bold.ttf"
"$work/video" words | while IFS='|' read -r n title big small; do
  if [ "$title" = 1 ]; then at=center a=190 b=52 x=0 y1=-60 y2=80; else at=west a=120 b=46 x=130 y1=0 y2=88; fi
  case "$small" in *'\n'*) [ "$title" = 1 ] && y1=-90 y2=85;; esac         # two lines of small ones
  magick -size 1920x400 xc:none -font "$bold" -gravity "$at" \
    -fill white -pointsize "$a" -annotate "0x-10+$x+$y1" "$big" -fill '#ffc870' -pointsize "$b" -annotate "0x-10+$x+$y2" "$small" \
    \( +clone -background black -shadow 100x4+0+3 \) \( -clone 0 -background black -shadow 100x12+0+3 \) -reverse -background none -layers merge +repage \
    -gravity center -extent 1920x400 -depth 8 "rgba:$work/words/$n.rgba"
done

if [ "${1:-}" = dry ]; then "$work/video" "$work/words" dry "${@:2}"; exit; fi

out="$root/out/flightsim-video.mp4"; which=()
if [ "${1:-}" = shot ]; then out="$root/out/flightsim-shot.mp4"; which=("${@:2}"); fi
"$work/video" "$work/words" "$work/sound" ${which[@]+"${which[@]}"} |
  ffmpeg -nostdin -v error -y "${raw[@]}" -i - -c:v libx264 -preset medium -crf 17 -pix_fmt yuv420p "$work/picture.mp4"
ffmpeg -nostdin -v error -y -i "$work/picture.mp4" -f f32le -ar 48000 -ac 2 -i "$work/sound" -c:v copy \
  -af loudnorm=I=-14:TP=-1.5:LRA=11 -ar 48000 -c:a aac -b:a 256k -shortest -movflags +faststart "$out"
echo "$out"
if [ "${1:-}" != shot ]; then         # and one that is quick to send
  ffmpeg -nostdin -v error -y -i "$out" -vf scale=1280:720:flags=lanczos -c:v libx264 -preset medium -crf 25 -pix_fmt yuv420p -c:a copy -movflags +faststart "${out%.mp4}-small.mp4"
  echo "${out%.mp4}-small.mp4"
fi
