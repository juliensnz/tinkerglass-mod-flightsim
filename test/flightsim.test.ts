// The sim's flight, course and picture, and the radio's Wi-Fi joystick against a module played on 127.0.0.1.
// Run: npx tsx --test mods-external/flightsim/test/*.test.ts (TG_ASAN=1: with the sanitizers)
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { rmSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { tmpDir } from "../../../host/leftovers.ts";
import { ccSanitized, hostC } from "../../../host/testing.ts";

const { after, before, test } = hostC;

const DIR = resolve(dirname(fileURLToPath(import.meta.url)));
const BIN = tmpDir("tg-flightsim-");

before(() => {
  for (const name of ["sim_test", "elrs_test"])
    ccSanitized(join(BIN, name), join(DIR, `${name}.c`), ["-O2", "-Wall", "-Wextra", "-std=gnu11", "-pthread", "-lm"]);
});
after(() => rmSync(BIN, { recursive: true, force: true }));

function passes(name: string): void {
  const r = spawnSync(join(BIN, name), [], { encoding: "utf8", timeout: 120_000 });
  assert.equal(r.status, 0, `the C test failed (${r.signal ?? r.status}):\n${r.stdout ?? ""}${r.stderr ?? ""}`);
}

test("the quad flies as the sticks say, the course can be flown, the picture is whole", () => passes("sim_test"));
test("the radio's module is found, asked, heard, lost and let go", () => passes("elrs_test"));
