---
name: goggles-push
description: Build the Flight Sim mod and load it into the RAM of the DJI goggles connected over USB, then check that it runs. Use when the user wants to try, push, install or test a change on the goggles.
---

It restarts the goggles' UI, so push only when the user asked for it or agreed.

1. `tools/test.sh`: stop if a test fails.
2. `../../tg status`: no device means the goggles are not connected or ADB is off (`../../tg adb`).
3. `tools/push.sh`. The last line must say "running from RAM and healthy".
4. `../../tg status` must list `flightsim` with the version of `mod.json`.

Tell the user: a restart of the goggles removes it, and **Network** has to be switched on again before flying.
