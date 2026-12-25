---
name: readme-shots
description: Redraw the screenshots in the Flight Sim's README after the look, the courses or the readings on screen changed.
---

1. `tools/shots.sh` draws all of them into `docs/screenshots` in a few seconds, on the computer.
2. Look at every one (a sheet: `magick montage docs/screenshots/*.jpg -tile 3x -geometry 620x+4+4 <file>`).
3. A dull or broken one: `tools/shots.sh scan 3` makes sheets of candidates in the checkout's `out/flightsim-shots`, one
   every 3 s. Put the better time into the table at the top of `tools/shots.c` and go to 1.
