---
name: goggles-fps
description: Measure the Flight Sim's frame rate on the real goggles, before and after a change, or compare its flight models. Use for anything about fps, speed, stutter or performance of the sim.
---

The goggles must be connected, with the version to measure pushed (skill `goggles-push`) and nobody flying.

- `tools/fps.sh "3 0" "2 0"`: the autopilot in Canyon and Downtown. Numbers are course and game, from 0: courses Meadow,
  Crossover, Downtown, Canyon, Slalom, Towers, Foundry; games race, shooter, landing, car chase, free flight.
- `tools/fps.sh --radio "3 4 0" "3 4 1"`: a played radio flies; the third number is the model, 0 Betaflight, 1 simple.
  Only free flight (game 4): anything else could write scores of nobody. Switch Network off first, or a real radio may
  be found as well.

Each takes some 12 s. Runs differ by about 1 fps: for a comparison do each twice, in turn (a b a b), and compare the
"picture" and "flight" times too. "a smaller picture from here on" means that it was below 57 fps for 2 s.
The script puts the course, the game and the settings back; check that it said nothing about failing to.
