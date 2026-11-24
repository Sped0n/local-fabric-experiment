// Destructive to fixture state only. Reserve the free rule slots and use a disposable contact/light.
import assert from "node:assert/strict";
import { writeFile } from "node:fs/promises";
import { setTimeout as sleep } from "node:timers/promises";
import { createClient } from "../components/http_server/web/mcp.js";

const { FABRIC_URL, FABRIC_TOKEN, FABRIC_PIPE, CONTACT_ID, LIGHT_ID } =
  process.env;
assert(FABRIC_URL && FABRIC_TOKEN && FABRIC_PIPE && +CONTACT_ID && +LIGHT_ID);
const c = createClient(FABRIC_TOKEN, FABRIC_URL),
  read = (k) => c.read(`fabric://${k}`);
const devices = (await read("devices/state")).devices;
const door = {
  device: +CONTACT_ID,
  endpoint: 2,
  cluster: "boolean_state",
  property: "state",
};
const lamp = {
  device: +LIGHT_ID,
  endpoint: 1,
  cluster: "on_off",
  property: "on",
};
const value = (p) =>
  devices[p.device].endpoints[p.endpoint].clusters[p.cluster].properties[
    p.property
  ].value;
const get = async (p) =>
  (
    await read(
      `devices/${p.device}/endpoints/${p.endpoint}/clusters/${p.cluster}/properties/${p.property}`,
    )
  ).value;
function fixture(cl, prop) {
  for (const [id, d] of Object.entries(devices))
    for (const [ep, e] of Object.entries(d.endpoints))
      if (d.online && e.clusters[cl]?.properties[prop]?.value != null)
        return { device: +id, endpoint: +ep, cluster: cl, property: prop };
  throw Error(`need ${cl}.${prop}`);
}
const temp = fixture("temperature_measurement", "temperature_celsius"),
  hum = fixture("relative_humidity_measurement", "humidity_percent"),
  lux = fixture("illuminance_measurement", "illuminance_lux"),
  thermostat = fixture("thermostat", "local_temperature_c"),
  pressure = fixture("pressure_measurement", "pressure_hpa");
const initialDoor = value(door),
  initialLamp = value(lamp);
assert.equal(typeof initialDoor, "boolean");
assert.equal(typeof initialLamp, "boolean");
const rules = () => read("automation/rules"),
  runs = async () => (await read("automation/runs")).finished;
const free = (await rules()).flatMap((r, i) => (r ? [] : [i + 1]));
const count = Number(process.argv[2] ?? free.length),
  rounds = Number(process.argv[3] ?? 6);
assert(Number.isInteger(count) && count > 0 && count <= free.length);
assert(Number.isInteger(rounds) && rounds > 0);
assert(
  (await read("automation/runs")).capacity >= count,
  "need trace capacity for one full batch",
);
const owner = `pipeline-${Date.now()}-`,
  slots = free.slice(0, count);
const note = (step) =>
  `automation.invoke_local('demo.enqueue_note',{text='${step}'})`;
function definition(i) {
  const [a, b] = [
    [temp, hum],
    [lux, temp],
    [hum, lux],
  ][i % 3];
  const prop = (p) =>
    `matter.get_property(${p.device},${p.endpoint},'${p.cluster}','${p.property}')`;
  const light = (on) =>
    `matter.invoke_action(${lamp.device},${lamp.endpoint},'on_off','set',{on=${on}})`;
  const source = [
    "local v=event.current; if not v.door or event.previous.door then return end",
    `local samples={v.a,v.b,${prop(thermostat)},${prop(lux)},${prop(pressure)}}`,
    "for j=1,5 do if not samples[j] or samples[j]<-100 or samples[j]>20000 then return automation.skip('fixture value out of range') end end",
    "if not v.clock then return end",
    ...(i === 0 ? [light(true)] : []),
    note("start"),
    "automation.delay(1)",
    note("middle"),
    "automation.delay(1)",
    ...(i === 0 ? [light(false)] : []),
    note("end"),
  ].join("\n");
  return {
    title: owner + i,
    enabled: true,
    when: [
      { ...door, name: "door" },
      { ...a, name: "a" },
      { ...b, name: "b" },
      { clock: "minute", name: "clock" },
    ],
    source,
  };
}
async function until(fn, label, timeout = 10000) {
  const end = Date.now() + timeout;
  do {
    const v = await fn();
    if (v) return v;
    await sleep(70);
  } while (Date.now() < end);
  throw Error("timeout: " + label);
}
async function setDoor(v) {
  await writeFile(
    FABRIC_PIPE,
    JSON.stringify({ Name: "SetBooleanState", EndpointId: 2, NewState: v }) +
      "\n",
  );
  await until(async () => (await get(door)) === v, "contact");
}
async function setLamp(v) {
  await c.call("device.action", {
    device_id: lamp.device,
    endpoint_id: 1,
    cluster: "on_off",
    action: "set",
    arguments: { on: v },
  });
  await until(async () => (await get(lamp)) === v, "lamp");
}
// Timed inputs have no baseline before SNTP. Wait for evidence of wall time from this boot.
await until(
  async () => (await read("activity")).some((row) => row.time),
  "synchronized fixture clock",
  90000,
);
const samples = [];
try {
  if (initialDoor) await setDoor(false);
  if (initialLamp) await setLamp(false);
  for (let i = 0; i < count; i++) {
    assert.equal((await rules())[slots[i] - 1], null);
    await c.call("rule.save", { slot: slots[i], definition: definition(i) });
  }
  await sleep(300);
  for (let j = 0; j < rounds; j++) {
    const before = Math.max(0, ...(await runs()).map((r) => r.id));
    await setDoor(true);
    const rr = await until(async () => {
      const x = (await runs()).filter(
        (r) => r.id > before && r.title.startsWith(owner),
      );
      return x.length >= count ? x : false;
    }, "terminal traces");
    assert.deepEqual(new Set(rr.map((r) => r.slot)), new Set(slots));
    assert.equal(rr.length, count);
    assert(
      rr.every((r) => r.outcome === "completed" && r.elapsed_ms >= 2000),
      JSON.stringify(rr.filter((r) => r.outcome !== "completed")),
    );
    const times = await until(async () => {
      const history = await read("activity");
      const since = history.find(
        (x) => x.device === door.device && x.property === "state" && x.current,
      )?.uptime_ms;
      const lights = history.filter(
        (x) =>
          x.device === lamp.device &&
          x.endpoint === lamp.endpoint &&
          x.property === "on" &&
          x.uptime_ms >= since,
      );
      const on = lights.find((x) => x.current),
        off = lights.find((x) => !x.current);
      return on && off && off.uptime_ms > on.uptime_ms
        ? {
            doorMs: since,
            on: on.uptime_ms - since,
            off: off.uptime_ms - since,
            lastStart: Math.max(...rr.map((r) => r.uptime_ms)) - since,
            finish:
              Math.max(...rr.map((r) => r.uptime_ms + r.elapsed_ms)) - since,
          }
        : false;
    }, "reported pulse");
    samples.push(times);
    await setDoor(false);
    await sleep(150);
  }
  console.log(JSON.stringify({ count, rounds, samples }));
} finally {
  for (const [i, r] of (await rules()).entries())
    if (slots.includes(i + 1) && r?.title?.startsWith(owner))
      await c.call("rule.remove", { slot: i + 1 });
  if ((await get(door)) !== initialDoor) await setDoor(initialDoor);
  if ((await get(lamp)) !== initialLamp) await setLamp(initialLamp);
}
