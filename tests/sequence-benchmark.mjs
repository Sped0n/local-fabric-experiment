import { ruleClient } from "./rule-client.mjs";
// S31, isolated empty rules partition, SNTP synchronized. No Matter fixture needed for scheduler timing.
// Use CONFIG_FABRIC_AUTOMATION_TIMING for worker time and wake lateness (not network latency).
import assert from "node:assert/strict";
import { createClient } from "../components/http_server/web/mcp.js";
const { FABRIC_URL: url, FABRIC_TOKEN: token } = process.env;
assert(url && token, "set FABRIC_URL and FABRIC_TOKEN");
const client = createClient(token, url + "/mcp"),
  rules = () => client.read("fabric://automation/rules"),
  sleep = (ms) => new Promise((r) => setTimeout(r, ms));
assert.equal((await rules()).length, 0, "requires an empty test board");
const writer = ruleClient(client),
  ids = [];
const start = Date.now();
try {
  for (let i = 0; i < 32; i++) {
    ids.push(
      await writer.create({
        title: "bench-sequence-" + i,
        enabled: true,
        when: [{ name: "clock", clock: "minute" }],
        source: `local minute=event.current.clock.minute; automation.delay(3); automation.delay(1+(minute+${i})%32)`,
      }),
    );
  }
  let last = 0,
    batches = 0;
  while (batches < 3 && Date.now() - start < 260000) {
    const { finished } = await client.read("fabric://automation/traces");
    const batch = finished.filter(
      (r) =>
        r.id > last && r.outcome === "completed" && ids.includes(r.rule_id),
    );
    if (new Set(batch.map((r) => r.rule_id)).size === 32) {
      last = Math.max(...batch.map((r) => r.id));
      console.log("completed batch", ++batches, Date.now() - start);
    }
    await sleep(550);
  }
  assert.equal(batches, 3);
} finally {
  await writer.clear();
}
