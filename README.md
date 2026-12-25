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

The video and the pictures were drawn by the sim's own code on a computer, at a steady 60 frames a second. The video is
of an earlier version, before there were hills.

Besides the races there are, on the same courses: a **shooter** with waves of drones at night, a **landing** challenge, a
**car chase**, and **free flight** without a clock.

| Shooter | | |
|---|---|---|
| ![Shooter](docs/screenshots/shooter-1.jpg) | ![Shooter](docs/screenshots/shooter-2.jpg) | ![Shooter](docs/screenshots/shooter-3.jpg) |
| **Landing** | **Car chase** | |
| ![Landing](docs/screenshots/landing.jpg) | ![Car chase](docs/screenshots/chase.jpg) | |

Status: **alpha.** Flown on the goggles (firmware 01.00.1600) with a RadioMaster Pocket. With the autopilot
it runs at 56 to 58 frames a second, whatever the game and course. Heavy scenes go to the smaller picture by themselves. The Wi-Fi's delay and jitter are still to be measured.

## What it needs

- Goggles 3, and the Network mod.
- An ExpressLRS TX module with an ESP32, firmware 3.4.0 or later (the first release with its "Wi-Fi joystick").

## Installing

From the [tinkerglass web app](https://tinkerglass.org/app/): turn on **Developer mode** and tick **Show and install
untrusted mods**, as this is an alpha mod by a third party. It needs a tinkerglass with SDK 1.9.0 or later.

## Using it

1. Once, on the computer: `tg network --mode=join --ssid="ExpressLRS TX" --psk=expresslrs` (or the Network panel of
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

All of them lie in hills: fly low over a crest, land on a slope. What stands there stands on level spots.

A run goes from end to end instead of round and round: after the finish the quad stands on the start again.

**Left** and **Right** choose the race while the quad stands disarmed, or while the sim waits for the radio. Each keeps
its own best laps and has times for gold, silver and bronze. The obstacles go by the lap's clock, so every lap finds
them the same; touching one is a crash.

At each gate your time shows with the gap to your best lap, green or red. The best lap flies along as a blue ghost (the
**Ghost** setting; hidden when closer than 1.5 m). The five best laps are listed while the quad stands disarmed.

**Up** and **Down**, while the quad stands disarmed, choose the game: race, shooter, landing, car chase, free flight.

### The flight model

**Flight model** on the mod's page is **Betaflight** or **Simple**.

- **Betaflight**: the filters, rates, PIDs, airmode and mixer of [Betaflight](https://github.com/betaflight/betaflight)
  2026.12.2 themselves, with its default tune, hold a 5" quad of 700 g on six cells: four motors that take time to spin up,
  inertia, a battery that sags, drag, and prop wash when it sinks into its own air. The numbers are what such a quad is
  known for; none was measured on one. **Max rate** and **Expo** become its "Actual" rates. It hovers at a lower
  throttle than the simple one, falls faster with the throttle closed, and yaws more slowly than it rolls.
- **Simple**: turns just as the sticks say, whatever happens. The autopilot always flies this one.

### The shooter

Take off, and the first wave comes. The guns shoot where the camera looks: get a target near the cross and it turns green,
then they fire by themselves and reckon with the target's speed. With **Guns** set to **AUX2** they fire only while that
switch (channel 6) is on; it works with Automatic too. An arrow points to the nearest target when none is in view.

| Target | Points | |
|---|---|---|
| Balloon | 50 | hangs there; the first three waves only |
| Red drone | 100 | flies the course |
| Purple drone | 200 | from wave 3: takes two hits, and shoots back |
| Carrier | 1000 | every wave from the 5th on: slow, takes many hits, shoots three at a time |

Targets shot within 4 s of each other count up to five times. A wave done gives points too, more when it was quick, and
one bar of the shield back. The shield has five; a hit, a crash or flying into a drone takes one, and without any the
game is over. Their shots are slower than you: a change of course avoids them. Each course keeps its five best scores.

### Landing

Ten pads float over the course, one after the other and the same in every game: first wide ones, then smaller, higher and
moving ones. Stand still on one for 0.7 s and it counts: the nearer to its middle, the softer and the sooner, the more
(a **bullseye** is within 25 cm). Faster than 5 m/s is a crash; three of those end the game, and quads left
at the end give points. The camera stands as in the other games (in flight, **Up** and **Down** tilt it, also downwards), and the
panel on the right shows the pad from above, and how high you are over it.

### Car chase

Take off and stay behind the car. Within 12 m and with the car in the picture you get points, more when closer, and up to
five times as many the longer you stay there. The car gets faster, to 61 km/h, and brakes for corners. Beyond 20 m
you lose contact, and without any the game is over. A crash costs a quarter of it; the car waits for you then. Do not
touch the car.

### Buttons

| Button | |
|---|---|
| OK | back to the start |
| Left / Right | another course, when disarmed on the ground |
| Up / Down | another game, when disarmed on the ground; in flight the camera angle, until you leave |
| Back | leave |

After a crash in a race the quad stands before the next gate, and the lap goes on. The settings (flight mode, rates, expo, camera,
channel order, arm switch) are on the mod's page and count from the next start.

Network and the ELRS Backpack mod both need the goggles' Wi-Fi: Backpack steps aside while Network is on.

The goggles do not go to sleep while you fly, nor for 5 minutes after the last stick or button.

## How it works

- `hook/awake.c`: that. It runs inside DJI's UI, whose idle timer it holds while the sim has its lock.
- `src/land.c`: the hills, heights every 4 m, drawn and flown over as the same triangles. The courses are written for
  level ground; `src/world.c` levels a spot under what belongs together and lifts it as one.
- `src/elrs.c`: the module broadcasts `ELRS`, version, port and name to UDP port 11000 every 5 s; the sim answers with
  `POST /udpcontrol?action=joystick_begin&interval=4000&channels=8` and gets frames of 1, count, and 16-bit
  little-endian channels (0 to 0x7fff). 300 ms without one disarms and asks again; leaving sends `joystick_end`. The
  protocol is described in ExpressLRS's `src/lib/WIFI/wifiJoystick.h`. It has no password: anyone on the same network
  can send sticks.
- `src/quad.c`: the four motors, propellers and the battery, 2000 steps a second, and the forces and turns they make.
- `betaflight/`: `src/` is what the sim uses of Betaflight, unchanged, copied by `vendor.sh`; `port/` tells it what it runs
  on; `fc.c` calls it step by step (`src/fc.h`) and stands in for the rest of it: no scheduler, ports, CLI or modes.
- `src/sim.c`: 1000 steps a second; laps, gates, crashes, the ground. In the simple model rates follow the sticks with a small lag, thrust 6:1, drag for some 40 m/s.
- `src/race.c`: the splits, the ghost (25 positions a second) and the best laps, kept in a file for each race in the
  mod's data folder. The file is tied to the course: other gates start a new list. To clear it, delete the file.
- `src/combat.c`: the shooter: waves, guns, hits, score. The targets fly what the autopilot flew on that course, recorded
  when it is opened, so they never go through a wall.
- `src/landing.c`: the pads, placed where there is nothing around or above them.
- `src/chase.c`: the car and its road, found on a map of what stands on the course, and the speed each corner allows.
- `src/courses.h`: the races: gates, things, moving obstacles, medal times, colours. A new one is a table there; the test
  has the autopilot fly every race without a crash.
- `src/world.c`: builds a race from its table, to see and to hit.
- `src/ground.c`: the noise for grass and clouds, and the trodden track along the course, made at the start.
- `src/render.c`: sky, ground, shadows and triangles, drawn by the CPU at 960x540 (or 640x360: the **Picture** setting;
  Auto changes to it for the rest of a race after 2 s below 57 frames a second) in strips on three threads, and enlarged smoothly.
- `src/main.c`: the loop, through the SDK's `tg_ui`.
- `src/overlay.c`: the text over the picture, redrawn only when it changes.

The log (`tg logs --mod=flightsim`) says once a minute and at the end how long the parts of a frame took.

## Build and test

The sim draws straight into the display's frame (`tg_ui_frame_get`), which tinkerglass does not have yet: it is
[proposed there](https://github.com/tinkerglass-org/tinkerglass/pull/333). Until it is merged, build with that branch
(Node 24, pnpm and the Android NDK):

```sh
git clone -b users/juliensnz/ui-video-frames https://github.com/juliensnz/tinkerglass
cd tinkerglass && pnpm install
git clone https://github.com/juliensnz/tinkerglass-mod-flightsim mods-external/flightsim
pnpm tg dev build --experimental
mods-external/flightsim/tools/test.sh                      # with the sanitizers
pnpm tg dev push flightsim --allow-untrusted               # RAM install; a reboot undoes it
pnpm tg dev pack --dir=mods-external/flightsim             # out/tinkerglass-mod.zip, as it is released
```

[The patch](patches/tinkerglass-ui-frame.patch) is the same for the older tinkerglass `4baec71d`, where `pnpm tg` is `./tg`.

## License

AGPL-3.0-or-later, except `betaflight/`: GPL-3.0-or-later, as [Betaflight](https://github.com/betaflight/betaflight) is, whose
authors hold the copyright of `betaflight/src/`. The Wi-Fi joystick's protocol is [ExpressLRS](https://github.com/ExpressLRS/ExpressLRS)'s; no code of
theirs is in here.
