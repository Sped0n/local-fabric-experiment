// Uses ALL 32 slots on a disposable board. Run fill, reboot the board, then run restore.
import assert from "node:assert/strict";
import { writeFile } from "node:fs/promises";
import { createClient } from "../components/http_server/web/mcp.js";
const { FABRIC_URL: url, FABRIC_TOKEN: token, FABRIC_PIPE: pipe } = process.env;
const phase = process.argv[2];
if (!url || !token || !pipe || !["fill", "restore", "clean"].includes(phase)) {
  throw Error("Set FABRIC_URL/TOKEN/PIPE; choose fill, restore or clean");
}
const c = createClient(token, url + "/ui/mcp"),
  rules = () => c.read("fabric://automation/rules"),
  pause = (ms) => new Promise((r) => setTimeout(r, ms));
const prefix = "slots32-e2e-";
async function clean() {
  for (const { rule_id, revision, title } of await rules()) {
    if (title.startsWith(prefix)) {
      await c.call("rule.remove", { rule_id, revision });
    }
  }
}
async function main() {
  if (phase === "clean") {
    return clean();
  }
  const initial = await rules();
  assert.equal(initial.length, phase === "fill" ? 0 : 32);
  if (phase === "fill") {
    assert(
      initial.every((r) => r === null),
      "all slots must be empty",
    );
  } else {
    assert(
      initial.every((r, i) => r?.title === prefix + (i + 1)),
      "expected the test-owned slots after reboot",
    );
  }
  const match = Object.entries(
    (await c.read("fabric://devices/state")).devices,
  ).find(([, d]) => d.online && d.endpoints["2"]?.clusters.boolean_state);
  assert(match, "wait for contact fixture to come online");
  const when = {
      device: Number(match[0]),
      endpoint: 2,
      cluster: "boolean_state",
      property: "state",
    },
    uri = `fabric://devices/${when.device}/endpoints/2/clusters/boolean_state/properties/state`;
  function definition(slot, replaced = false) {
    let source = `return '${replaced ? "replacement" : slot}:' .. (event.current and 'on' or 'off')\n--`;
    const def = {
      title: prefix + slot,
      enabled: true,

      when,
      source,
    };
    def.source += "x".repeat(3072 - Buffer.byteLength(JSON.stringify(def)));
    assert.equal(Buffer.byteLength(JSON.stringify(def)), 3072);
    return def;
  }
  if (phase === "fill") {
    for (let slot = 1; slot <= 32; slot++) {
      await c.call("rule.create", { definition: definition(slot) });
    }
    const { rule_id, revision } = (await rules()).find(
      (r) => r.title === prefix + 17,
    );
    await c.call("rule.update", {
      rule_id,
      revision,
      definition: definition(17, true),
    });
  } else {
    for (let slot = 1; slot <= 32; slot++) {
      assert.equal(
        initial[slot - 1].source,
        definition(slot, slot === 17).source,
      );
    }
  }
  const before = (await c.read(uri)).value;
  assert.equal(typeof before, "boolean");
  await pause(400);
  const start = Date.now();
  await writeFile(
    pipe,
    JSON.stringify({
      Name: "SetBooleanState",
      EndpointId: 2,
      NewState: !before,
    }) + "\n",
  );
  for (let i = 0; ; i++) {
    const { finished } = await c.read("fabric://automation/traces");
    if (
      Array.from({ length: 32 }, (_, j) => j + 1).every((j) =>
        finished.some(
          (r) =>
            r.title === prefix + j &&
            r.reason ===
              `${j === 17 ? "replacement" : j}:${before ? "off" : "on"}`,
        ),
      )
    ) {
      break;
    }
    if (i === 25) {
      throw Error("not all matching Lua bodies executed");
    }
    await pause(200);
  }
  console.log(
    `PASS ${phase}: all 32 full-size rules executed on one contact report, including replacement (${Date.now() - start} ms including MCP readback)`,
  );
  if (phase === "restore") {
    await clean();
  }
}
await main();
