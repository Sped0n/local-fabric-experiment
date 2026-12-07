import { ruleClient } from "./rule-client.mjs";
// S31 benchmark. Requires free rule slots on an otherwise idle board and SNTP sync.
// Enable CONFIG_FABRIC_AUTOMATION_TIMING for on-board `rule_timing` UART samples.
import assert from "node:assert/strict";
import { createClient } from "../components/http_server/web/mcp.js";
const { FABRIC_URL: url, FABRIC_TOKEN: token } = process.env;
if (!url || !token) {
  throw Error("Set FABRIC_URL and FABRIC_TOKEN");
}
const m = createClient(token, url + "/ui/mcp"),
  rows = () => m.read("fabric://automation/rules"),
  wait = (ms) => new Promise((r) => setTimeout(r, ms)),
  prefix = "minute-bench-";
async function clean() {
  for (const r of await rows()) {
    if (r.title?.startsWith(prefix)) {
      await m.call("rule.remove", { rule_id: r.rule_id, revision: r.revision });
    }
  }
}
if (process.argv[2] === "clean") {
  await clean();
  process.exit(0);
}
const writer = ruleClient(m),
  ids = [],
  available = 32 - (await rows()).length;
assert(available >= 2, "need two or more free slots");
const match = Object.entries(
  (await m.read("fabric://devices/state")).devices,
).find(([, d]) => d.online && d.endpoints["2"]?.clusters.boolean_state);
assert(match, "commission the Chipmunk contact fixture");
const when = [
  {
    name: "occupied",
    device: Number(match[0]),
    endpoint: 2,
    cluster: "boolean_state",
    property: "state",
  },
  { name: "clock", clock: "minute" },
];
const source = `local function ready(s)
  return s.occupied and s.clock.weekday == 5 and s.clock.hour >= 18 and s.clock.hour < 22
end
local p,c=event.previous,event.current
if ready(c) and not ready(p) then return 'edge:' .. c.clock.minute end
return c.clock.weekday .. ':' .. c.clock.hour .. ':' .. c.clock.minute`;
const phase = async (count, samples) => {
  while (ids.length < count) {
    ids.push(
      await writer.create({
        enabled: true,
        title: prefix + ids.length,
        when,
        source,
      }),
    );
  }
  let last,
    seen = 0;
  const until = Date.now() + (samples + 1) * 65000;
  while (seen < samples && Date.now() < until) {
    await wait(1300);
    const { finished } = await m.read("fabric://automation/traces");
    const rs = finished.filter((r) => ids.includes(r.rule_id));
    if (
      new Set(rs.map((r) => r.rule_id)).size !== count ||
      !rs.every((r) => r.reason === rs[0].reason) ||
      rs[0].reason === last
    ) {
      continue;
    }
    last = rs[0].reason;
    seen++;
    console.log(`${count} rules: tick ${seen} at ${last}`);
  }
  assert.equal(seen, samples, "missing synchronized minute wakes");
};
try {
  await phase(1, 1);
  await phase(available, 3);
} finally {
  await writer.clear();
}
