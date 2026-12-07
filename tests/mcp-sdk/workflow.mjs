// Requires room for one rule and a disposable contact + light fixture.
import assert from "node:assert/strict";
import { randomUUID } from "node:crypto";
import { constants } from "node:fs";
import { open } from "node:fs/promises";
import { setTimeout as sleep } from "node:timers/promises";
import {
  Client,
  StreamableHTTPClientTransport,
} from "@modelcontextprotocol/client";

const env = process.env;
function positive(key) {
  const n = Number(env[key]);
  assert(Number.isSafeInteger(n) && n > 0, `Set ${key} to a positive integer`);
  return n;
}
const contact = positive("CONTACT_ID"),
  contactEp = positive("CONTACT_EP");
const light = positive("LIGHT_ID"),
  lightEp = positive("LIGHT_EP");
assert(
  contact !== light && env.FABRIC_URL && env.FABRIC_TOKEN && env.FABRIC_PIPE,
);
const metadata = "fabric://devices/metadata",
  rules = "fabric://automation/rules",
  traces = "fabric://automation/traces";
const on = `fabric://devices/${light}/endpoints/${lightEp}/clusters/on_off/properties/on`;
const sensor = `fabric://devices/${contact}/endpoints/${contactEp}/clusters/boolean_state/properties/state`;
const title = `sdk-${randomUUID().slice(0, 8)}`;
const options = { timeout: 7000, cacheMode: "bypass" };
const client = new Client(
  { name: "fabric-workflow-test", version: "1" },
  { versionNegotiation: { mode: "auto" } },
);
async function read(uri) {
  return JSON.parse(
    (await client.readResource({ uri }, options)).contents[0].text,
  );
}
function call(name, args) {
  return client.callTool({ name, arguments: args }, undefined, options);
}
async function success(name, args) {
  const r = await call(name, args);
  assert(!r.isError, `${name}: ${r.content[0].text}`);
  return r.content[0].text;
}
async function until(label, check) {
  const end = Date.now() + 10000;
  do {
    const result = await check();
    if (result) {
      return result;
    }
    await sleep(100);
  } while (Date.now() < end);
  throw Error(`Timed out: ${label}`);
}
async function lightOn(value) {
  await success("device.invoke", {
    device_id: light,
    endpoint_id: lightEp,
    cluster: "on_off",
    action: "set",
    arguments: { on: value },
  });
}
const pipe = await open(
  env.FABRIC_PIPE,
  constants.O_WRONLY | constants.O_NONBLOCK,
);
const setContact = (value) =>
  pipe.write(
    JSON.stringify({
      Name: "SetBooleanState",
      EndpointId: contactEp,
      NewState: value,
    }) + "\n",
  );
let sub, originalContact, originalLight, originalName, originalRoom;
let changedIdentity = false,
  version = null,
  changedValues = false;
try {
  assert((await pipe.stat()).isFIFO());
  await client.connect(
    new StreamableHTTPClientTransport(new URL("/ui/mcp", env.FABRIC_URL), {
      requestInit: {
        headers: { Authorization: `Bearer ${env.FABRIC_TOKEN}` },
        redirect: "error",
      },
    }),
    options,
  );
  assert((await read(rules)).length < 32);
  const [nameplate, lamp] = await Promise.all(
    [contact, light].map(async (device_id) =>
      JSON.parse(await success("device.get", { device_id })),
    ),
  );
  assert(nameplate.online && lamp.online);
  originalName = nameplate.name;
  originalRoom = nameplate.room;
  originalContact = (await read(sensor)).value;
  originalLight = (await read(on)).value;
  assert.equal(typeof originalContact, "boolean");
  assert.equal(typeof originalLight, "boolean");
  const notified = new Set();
  client.setNotificationHandler("notifications/resources/updated", (n) =>
    notified.add(n.params.uri),
  );
  const uris = [metadata, rules, traces, on, sensor];
  sub = await client.listen({ resourceSubscriptions: uris }, options);
  assert.deepEqual(
    new Set(sub.honoredFilter.resourceSubscriptions),
    new Set(uris),
  );
  changedIdentity = true;
  await success("device.set_identity", {
    device_id: contact,
    name: title,
    room: "SDK Lab",
  });
  await until("metadata notification", () => notified.has(metadata));
  const entry = (await read(metadata)).devices[contact];
  assert.equal(entry.name, title);
  assert.equal(entry.room, "SDK Lab");
  assert.equal((await read(sensor)).value, originalContact);
  const definition = {
    enabled: true,
    title,
    when: {
      device: contact,
      endpoint: contactEp,
      cluster: "boolean_state",
      property: "state",
    },
    source: `if event.current == ${!originalContact} then automation.delay(1); matter.invoke_action(${light},${lightEp},'on_off','set',{on=${!originalLight}}) end`,
  };
  version = JSON.parse(await success("rule.create", { definition }));
  await until("rule saved notification", () => notified.has(rules));
  const saved = (await read(rules)).find((r) => r.rule_id === version.rule_id);
  assert.equal(saved.source, definition.source);
  assert.equal(saved.title, title);
  const rejected = await call("rule.update", {
    ...version,
    definition: { ...definition, source: "if then end" },
  });
  assert(rejected.isError, "invalid Lua replaced a valid rule");
  assert.deepEqual(
    (await read(rules)).find((r) => r.rule_id === version.rule_id),
    saved,
  );
  changedValues = true;
  await setContact(!originalContact);
  await until("contact, light and trace notifications", () =>
    [on, sensor, traces].every((uri) => notified.has(uri)),
  );
  assert.equal((await read(on)).value, !originalLight);
  const row = (await read(traces)).finished.find(
    (r) => r.rule_id === saved.rule_id && r.title === title,
  );
  assert(row && row.outcome === "completed" && row.elapsed_ms >= 1000);
  assert.deepEqual(await read(`${traces}/${row.id}`), row);
  const activity = await read("fabric://devices/activity");
  assert(
    activity.some(
      (r) =>
        r.device === contact &&
        r.endpoint === contactEp &&
        r.property === "state" &&
        r.current === !originalContact,
    ),
  );
  assert(
    activity.some(
      (r) =>
        r.device === light &&
        r.endpoint === lightEp &&
        r.property === "on" &&
        r.current === !originalLight,
    ),
  );
  notified.delete(rules);
  await success("rule.remove", version);

  await until("rule removed notification", () => notified.has(rules));
  assert.equal(
    (await read(rules)).find((r) => r.rule_id === version.rule_id),
    undefined,
  );
  version = null;
  assert.deepEqual(await read(`${traces}/${row.id}`), row);
  console.log(
    `PASS: rename/room, invalid edit preserved rule, physical report → delayed lamp action → trace #${row.id} (${row.elapsed_ms} ms), activity and trace after removal`,
  );
} finally {
  try {
    if (
      version &&
      (await read(rules)).find((r) => r.rule_id === version.rule_id)?.title ===
        title
    ) {
      await success("rule.remove", version);
    }
    if (changedValues) {
      await setContact(originalContact);
      if ((await read(on)).value !== originalLight) {
        await lightOn(originalLight);
      }
      await until(
        "restore fixture states",
        async () =>
          (await read(sensor)).value === originalContact &&
          (await read(on)).value === originalLight,
      );
    }
    if (changedIdentity) {
      await success("device.set_identity", {
        device_id: contact,
        name: originalName,
        room: originalRoom,
      });
      const restored = (await read(metadata)).devices[contact];
      assert.equal(restored.name, originalName);
      assert.equal(restored.room, originalRoom);
    }
  } finally {
    try {
      await sub?.close();
    } finally {
      await client.close();
      await pipe.close();
    }
  }
}
