// The sim's flight, course and picture, and the radio's Wi-Fi joystick against a module played on 127.0.0.1.
// Run: npx tsx --test mods-external/flightsim/test/*.test.ts (TG_ASAN=1: with the sanitizers)
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { globSync, rmSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { tmpDir } from "../../../host/leftovers.ts";
import { ccSanitized, hostC } from "../../../host/testing.ts";

const { after, before, test } = hostC;

const DIR = resolve(dirname(fileURLToPath(import.meta.url)));
const BIN = tmpDir("tg-flightsim-");

before(() => {
  for (const name of ["sim_test", "combat_test", "landing_test", "chase_test", "elrs_test"])
    ccSanitized(join(BIN, name), join(DIR, `${name}.c`), ["-O2", "-Wall", "-Wextra", "-std=gnu11", "-pthread", "-lm"]);
  // Betaflight's part, as mod.json builds it; its own warnings are not ours
  const bf = join(DIR, "../betaflight");
  const src = ["{common,config,fc,flight,pg}/*.c", "drivers/accgyro/*.c", "sensors/{boardalignment,gyro,gyro_init}.c"].flatMap((g) => globSync(join(bf, "src/main", g)));
  ccSanitized(join(BIN, "quad_test"), join(DIR, "quad_test.c"), ["-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-std=gnu11", "-D_GNU_SOURCE",
    "-I", join(bf, "port"), "-I", join(bf, "src/main"), "-I", join(bf, "src/platform/SIMULATOR"), join(bf, "fc.c"), ...src, "-lm"]);
});
after(() => rmSync(BIN, { recursive: true, force: true }));

function passes(name: string, ...args: string[]): void {
  const r = spawnSync(join(BIN, name), args, { encoding: "utf8", timeout: 120_000 });
  assert.equal(r.status, 0, `the C test failed (${r.signal ?? r.status}):\n${r.stdout ?? ""}${r.stderr ?? ""}`);
}

test("the quad flies as the sticks say, and every course can be flown", () => passes("sim_test", "flight"));
test("Betaflight holds the quad of four motors, and gets it round every course", () => passes("quad_test"));
test("the picture is whole, wherever one looks from", () => passes("sim_test", "picture"));
test("the shooter: what is shot, what shoots back, what counts", () => passes("combat_test"));
test("every pad can be landed on, and the middle and a soft touch count", () => passes("landing_test"));
test("the car finds a road on every course, and can be followed", () => passes("chase_test"));
test("the radio's module is found, asked, heard, lost and let go", () => passes("elrs_test"));
