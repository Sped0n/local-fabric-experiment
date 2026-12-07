import { ruleClient } from "./rule-client.mjs";
// Destructive to fixture state only. Reserve the free rule slots and use a disposable contact/light.
import assert from "node:assert/strict";
import { writeFile } from "node:fs/promises";
import { setTimeout as sleep } from "node:timers/promises";
import { createClient } from "../components/http_server/web/mcp.js";

const { FABRIC_URL, FABRIC_TOKEN, FABRIC_PIPE, CONTACT_ID, LIGHT_ID } =
  process.env;
assert(FABRIC_URL && FABRIC_TOKEN && FABRIC_PIPE && +CONTACT_ID && +LIGHT_ID);
const c = createClient(FABRIC_TOKEN, FABRIC_URL + "/ui/mcp"),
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
  for (const [id, d] of Object.entries(devices)) {
    for (const [ep, e] of Object.entries(d.endpoints)) {
      if (d.online && e.clusters[cl]?.properties[prop]?.value != null) {
        return { device: +id, endpoint: +ep, cluster: cl, property: prop };
      }
    }
  }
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
  traces = async () => (await read("automation/traces")).finished;
const available = 32 - (await rules()).length;
assert(count <= available, "not enough free rules");
const writer = ruleClient(c),
  ids = [];
const note = (step) =>
  `automation.call('demo.enqueue_note',{text='${step}'})`;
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
    if (v) {
      return v;
    }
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
  await c.call("device.invoke", {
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
  async () => (await read("devices/activity")).some((row) => row.time),
  "synchronized fixture clock",
  90000,
);
const samples = [];
try {
  if (initialDoor) {
    await setDoor(false);
  }
  if (initialLamp) {
    await setLamp(false);
  }
  for (let i = 0; i < count; i++) {
    ids.push(await writer.create(definition(i)));
  }
  await sleep(300);
  for (let j = 0; j < rounds; j++) {
    const before = Math.max(0, ...(await traces()).map((r) => r.id));
    await setDoor(true);
    const rr = await until(async () => {
      const x = (await traces()).filter(
        (r) => r.id > before && r.title.startsWith(owner),
      );
      return x.length >= count ? x : false;
    }, "terminal traces");
    assert.deepEqual(new Set(rr.map((r) => r.rule_id)), new Set(ids));
    assert.equal(rr.length, count);
    assert(
      rr.every((r) => r.outcome === "completed" && r.elapsed_ms >= 2000),
      JSON.stringify(rr.filter((r) => r.outcome !== "completed")),
    );
    const times = await until(async () => {
      const history = await read("devices/activity");
      const trigger = history.findIndex(
        (x) =>
          x.device === door.device &&
          x.endpoint === door.endpoint &&
          x.cluster === door.cluster &&
          x.property === door.property &&
          x.current,
      );
      if (trigger < 0) {
        return false;
      }
      // Newest first: identify this pulse by report order, not by a wall-clock comparison.
      const lights = history
        .slice(0, trigger)
        .filter(
          (x) =>
            x.device === lamp.device &&
            x.endpoint === lamp.endpoint &&
            x.cluster === lamp.cluster &&
            x.property === lamp.property,
        );
      if (lights[0]?.current !== false || lights[1]?.current !== true) {
        return false;
      }
      const ms = (row) => {
        assert(row.time > 0, "fixture clock not synchronized");
        return Math.round(row.time * 1000);
      };
      const doorMs = ms(history[trigger]),
        on = ms(lights[1]),
        off = ms(lights[0]);
      assert(
        doorMs <= on && on <= off && rr.every((r) => ms(r) >= doorMs),
        "board clock moved backwards during the round",
      );
      return {
        doorMs,
        on: on - doorMs,
        off: off - doorMs,
        lastStart: Math.max(...rr.map(ms)) - doorMs,
        finish: Math.max(...rr.map((r) => ms(r) + r.elapsed_ms)) - doorMs,
      };
    }, "reported pulse");
    samples.push(times);
    await setDoor(false);
    await sleep(150);
  }
  console.log(JSON.stringify({ count, rounds, samples }));
} finally {
  await writer.clear();
  if ((await get(door)) !== initialDoor) {
    await setDoor(initialDoor);
  }
  if ((await get(lamp)) !== initialLamp) {
    await setLamp(initialLamp);
  }
}
