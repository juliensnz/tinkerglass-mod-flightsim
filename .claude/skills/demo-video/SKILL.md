---
name: demo-video
description: Record the Flight Sim's demo video anew, or recut it, after the look, the courses or the games changed.
---

1. `tools/video.sh` records all of it (70 s, 1080p60, with sound) in a minute or two, on the computer, into the checkout's
   `out/flightsim-video.mp4`, and a smaller copy beside it. The same code gives the same video.
2. Heed its warnings: a crash in a shot, a game that is over, a course the pilot cannot fly cleanly.
   `tools/video.sh dry` says how calmly each shot is flown. Outside free flight's tricks, more than 100 deg/s or a change of
   500 deg/s^2 looks nervous: choose another moment, or calm the pilot (`along`, `line_speed` in `tools/video.c`).
3. Look at it: `ffmpeg -i <video> -vf "fps=1.25,scale=480:-1,tile=8x11" -frames:v 1 <sheet>.jpg`.
4. A dull or broken shot: `tools/video.sh scan 2 [race|shooter|landing|chase|free]` makes sheets of what there is to see when,
   in `out/flightsim-video-scan`. Put the better time into the table `SHOT` in `tools/video.c`; `tools/video.sh shot <n>`
   records that one alone, counted from 0. Changed courses or flight move the times.
5. The lengths there are in beats, 4 to a bar, and the music (`tools/sound.h`) follows them: keep each game's shots to
   whole bars.
6. Uploading is the user's to do. Then put the new link into the README, and a frame of the title into `docs/screenshots/video.jpg`.
