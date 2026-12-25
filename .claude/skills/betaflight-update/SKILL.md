---
name: betaflight-update
description: Move the Flight Sim to another release of Betaflight, or bring in more of its source files.
---

1. Clone the release (`git clone --depth 1 --branch <version> https://github.com/betaflight/betaflight`) outside this repository.
2. More files needed: add them to `parts` in `betaflight/vendor.sh`, and to the globs in `mod.json`, `tools/shots.sh`
   and `test/flightsim.test.ts` if they are in a folder those leave out.
3. `betaflight/vendor.sh <clone>` replaces `betaflight/src/`. Never edit that by hand.
4. Put the version into `betaflight/port/platform.h` and the README.
5. `tools/test.sh Betaflight`. Undefined symbols: a stand-in in `betaflight/fc.c`, as small as those there. Compare
   `processRx()` and the PID loop in the new `core.c` with `fc_step()`: what it does around the PIDs may have changed.
6. `tools/test.sh`, then build and measure on the goggles.
