# Flight Sim: working on this mod

An FPV simulator that runs on DJI Goggles 3, a [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) mod in C.
[README.md](README.md) says what it does and what each file is for: read "How it works" before changing code.

This repository lives in `mods-external/flightsim` of a tinkerglass checkout and builds only there. That checkout's
`AGENTS.md` applies too; its safety rules come first: never write `/system` on the goggles, never run DJI's self-tests.

## Commands

| | |
|---|---|
| `tools/test.sh [words of a test's name]` | the tests with the sanitizers; all of them take about a minute |
| `(cd ../.. && ./tg dev build --experimental)` | build for the goggles; warns that the code size is over budget: known |
| `tools/push.sh` | build and load into the goggles' RAM (skill `goggles-push`) |
| `tools/fps.sh "<course> <game>" ...` | frame rates on the goggles (skill `goggles-fps`) |
| `tools/shots.sh [scan]` | the README's pictures (skill `readme-shots`) |
| `tools/video.sh [shot <n>\|scan]` | the demo video, with its music (skill `demo-video`) |
| `(cd ../.. && ./tg logs --mod=flightsim)` | its log |

A tinkerglass newer than 0.4.0 has no `./tg`: there it is `pnpm tg`. The scripts in `tools/` find either.

## Rules

- A change to a course, the land or the flight must leave the autopilot able to fly every course: `tools/test.sh every`.
- 60 frames a second is the aim, and the goggles' four slow cores do all the drawing. After a change to `src/render.c`,
  `src/world.c` or `src/ground.c`, measure on the goggles before and after. Less detail is fine, fewer frames are not.
- `betaflight/src/` is Betaflight's own code: never edit it. Adapt `betaflight/port/` and `betaflight/fc.c`.
- Betaflight is there once, with global state: only the pilot's quad flies with it, the autopilot has the simple model.
- Values that others share (ports, files, limits) are in `contract.json`; the build makes `gen/` from it. Commit both.
- A new setting goes into `mod.json` and `settings()` in `src/main.c`, and counts from the next start of the sim.
- Moved gates end the best laps kept on that course: say so.
- Behaviour a pilot notices goes into the README; the version in `mod.json` goes up with each release.

## Releasing

- Only when asked: a pushed tag `v<version of mod.json>` makes `.github/workflows/ci.yml` publish the release and
  announce it to the public catalog. Try it before with `pnpm tg dev pack --dir=mods-external/flightsim` in tinkerglass.
- The GitHub repository needs the topic `tinkerglass-mod`, or the catalog refuses the release.
- The workflow is pinned to a tinkerglass commit, which decides the SDK of the release: goggles with an older
  tinkerglass cannot install it.

## Style

- C11 as it is here: short functions, `const` where it can be, one line where it reads well. Comments say why, in plain words.
- Commits: `<area>: <action>`, at most 72 characters, and at most three short sentences on why. No co-author trailers.
- Commit and push only when asked. The repository is public: no serials, addresses, names or files of DJI's.

## Traps

- `tg dev snap` ignores `--out=` and writes `snap-<time>.png` into the current folder. Its pictures mix two frames when
  something moves; that is not the renderer.
- Over USB the goggles never go to sleep: test `hook/awake.c` on battery.
- UDP port 9003 on the goggles belongs to DJI's `dji_sw_uav`. Look at `/proc/net/udp` before using a port there.
- `quad_t` is a system type on Macs. ASan pads tables made of a linker section (`betaflight/port/pg/pg.h`).
- After a push, Network has to be switched on again before the radio is found.
