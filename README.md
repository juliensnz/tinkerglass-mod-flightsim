# Flight Sim (`flightsim`)

A small FPV simulator that runs on the goggles, flown with an ExpressLRS radio over Wi-Fi: no PC, no cable.

```
radio ─► its ExpressLRS module (Wi-Fi mode) ))) UDP, stick positions ))) goggles' Wi-Fi (Network mod) ─► flightsim
```

[![Watch the demo on YouTube](https://img.youtube.com/vi/tGE7qOD4a0A/maxresdefault.jpg)](https://youtu.be/tGE7qOD4a0A)

**[Watch the demo on YouTube](https://youtu.be/tGE7qOD4a0A)**: a lap flown on the goggles, then the autopilot in the other races.

| Meadow | Crossover | Downtown |
|---|---|---|
| ![Meadow](docs/screenshots/meadow.jpg) | ![Crossover](docs/screenshots/crossover.jpg) | ![Downtown](docs/screenshots/downtown.jpg) |
| **Canyon** | **Slalom** | **Towers** |
| ![Canyon](docs/screenshots/canyon.jpg) | ![Slalom](docs/screenshots/slalom.jpg) | ![Towers](docs/screenshots/towers.jpg) |
| **Foundry** | | |
| ![Foundry](docs/screenshots/foundry.jpg) | | |

The video and the pictures were drawn by the sim's own code on a computer, at a steady 60 frames a second.

Status: **alpha.** Flown on the goggles (firmware 01.00.1600) with a RadioMaster Pocket. With the autopilot most races run
at 58 to 59 frames a second, Downtown at 55 and Canyon at 50. The Wi-Fi's delay and jitter are still to be measured.

## What it needs

- Goggles 3, and the Network mod.
- An ExpressLRS TX module with an ESP32, firmware 3.4.0 or later (the first release with its "Wi-Fi joystick").

## Using it

1. Once, on the computer: `./tg network --mode=join --ssid="ExpressLRS TX" --psk=expresslrs` (or the Network panel of
   the web app). The other way round works too: leave Network on **Hotspot** (2.4 GHz) and give the module the hotspot's
   name and password as its home network; or let both join the Wi-Fi you have.
2. On the radio: **ExpressLRS Lua > WiFi Connectivity > Enable WiFi**. The module stops its own radio link then: no
   real quad hears the sticks.
3. On the goggles: **More > tinkerglass > Mods > Network** on, then **Flight Sim**. Until the sticks arrive the quad
   flies the course by itself, and the screen says what is missing.
4. Throttle down, arm with AUX1, fly through the orange gates. The first one starts the lap.

| Race | | |
|---|---|---|
| Meadow | easy | wide gates around a field |
| Crossover | medium | a figure of eight, under a bridge and back over it |
| Downtown | medium, a run | through city streets, a corner at every crossing |
| Canyon | medium, a run | between cliffs, over ledges, under arches and down a shaft |
| Slalom | hard, a run | 26 gates, narrow ones left and right in five lanes, and hairpins both ways |
| Towers | hard | up round a tower, over its roof and straight down; then another the other way round |
| Foundry | extreme | a tunnel and back over it, a wall that slides across a gate, a turning arm, a door that rises and falls |

A run goes from end to end instead of round and round: after the finish the quad stands on the start again.

**Left** and **Right** choose the race while the quad stands disarmed, or while the sim waits for the radio. Each keeps
its own best laps and has times for gold, silver and bronze. The obstacles go by the lap's clock, so every lap finds
them the same; touching one is a crash.

At each gate your time shows with the gap to your best lap, green or red. The best lap flies along as a blue ghost (the
**Ghost** setting; hidden when closer than 1.5 m). The five best laps are listed while the quad stands disarmed.

| Button | |
|---|---|
| OK | back to the start |
| Left / Right | another race, when disarmed on the ground |
| Up / Down | camera angle, until you leave |
| Back | leave |

After a crash the quad stands before the next gate, and the lap goes on. The settings (flight mode, rates, expo, camera,
channel order, arm switch) are on the mod's page and count from the next start.

Network and the ELRS Backpack mod both need the goggles' Wi-Fi: Backpack steps aside while Network is on.

## How it works

- `src/elrs.c`: the module broadcasts `ELRS`, version, port and name to UDP port 11000 every 5 s; the sim answers with
  `POST /udpcontrol?action=joystick_begin&interval=4000&channels=8` and gets frames of 1, count, and 16-bit
  little-endian channels (0 to 0x7fff). 300 ms without one disarms and asks again; leaving sends `joystick_end`. The
  protocol is described in ExpressLRS's `src/lib/WIFI/wifiJoystick.h`. It has no password: anyone on the same network
  can send sticks.
- `src/sim.c`: 1000 steps a second. Rates follow the sticks with a small lag, thrust 6:1, drag for some 40 m/s.
- `src/race.c`: the splits, the ghost (25 positions a second) and the best laps, kept in a file for each race in the
  mod's data folder. The file is tied to the course: other gates start a new list. To clear it, delete the file.
- `src/courses.h`: the races: gates, things, moving obstacles, medal times, colours. A new one is a table there; the test
  has the autopilot fly every race without a crash.
- `src/world.c`: builds a race from its table, to see and to hit.
- `src/ground.c`: the noise for grass and clouds, and the trodden track along the course, made at the start.
- `src/render.c`: sky, ground, shadows and triangles, drawn by the CPU at 960x540 (or 640x360: the **Picture** setting;
  Auto changes to it for the rest of a race after 2 s below 57 frames a second) in strips on three threads, and enlarged smoothly.
- `src/main.c`: the loop, through the SDK's `tg_ui`.
- `src/overlay.c`: the text over the picture, redrawn only when it changes.

The log (`./tg logs --mod=flightsim`) says once a minute and at the end how long the parts of a frame took.

## Build and test

The sim draws straight into the display's frame (`tg_ui_frame_get`), which tinkerglass does not have yet: until it does,
apply [the patch](patches/tinkerglass-ui-frame.patch), made against tinkerglass `4baec71d`. In a
[tinkerglass](https://github.com/tinkerglass-org/tinkerglass) checkout:

```sh
git clone https://github.com/juliensnz/tinkerglass-mod-flightsim mods-external/flightsim
git apply mods-external/flightsim/patches/tinkerglass-ui-frame.patch
./tg dev build --experimental
npx tsx --test mods-external/flightsim/test/*.test.ts      # TG_ASAN=1: with the sanitizers
./tg dev push flightsim                                    # RAM install; a reboot undoes it
```

## License

AGPL-3.0-or-later. The Wi-Fi joystick's protocol is [ExpressLRS](https://github.com/ExpressLRS/ExpressLRS)'s; no code of
theirs is in here.
