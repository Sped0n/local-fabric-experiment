// Use only a disposable all-devices-app contact fixture. No project MCP client or hand-built requests.
import assert from "node:assert/strict";
import { constants } from "node:fs";
import { open } from "node:fs/promises";
import { setTimeout as sleep } from "node:timers/promises";
import {
  Client,
  StreamableHTTPClientTransport,
} from "@modelcontextprotocol/client";

const { FABRIC_URL, FABRIC_TOKEN, FABRIC_PIPE, CONTACT_ID } = process.env;
const device_id = Number(CONTACT_ID);
assert(
  FABRIC_URL &&
    FABRIC_TOKEN &&
    FABRIC_PIPE &&
    Number.isSafeInteger(device_id) &&
    device_id > 0,
  "Set FABRIC_URL, FABRIC_TOKEN, FABRIC_PIPE and CONTACT_ID",
);
const uri = `fabric://devices/${device_id}/endpoints/2/clusters/boolean_state/properties/state`;
const options = { timeout: 8000 };
const read = async (client, uri) =>
  JSON.parse((await client.readResource({ uri }, options)).contents[0].text);
const pipe = await open(FABRIC_PIPE, constants.O_WRONLY | constants.O_NONBLOCK);
const set = (value) =>
  pipe.write(
    JSON.stringify({
      Name: "SetBooleanState",
      EndpointId: 2,
      NewState: value,
    }) + "\n",
  );
let original,
  restore = false;
try {
  assert(
    (await pipe.stat()).isFIFO(),
    "expected the disposable contact's command FIFO",
  );
  // The second client must reconnect, re-read the current state, and listen again without a session ID.
  for (let pass = 0; pass < 2; pass++) {
    const client = new Client(
      { name: "local-fabric-interop", version: "1" },
      { versionNegotiation: { mode: { pin: "2026-07-28" } } },
    );
    let cancelResponse;
    const transport = new StreamableHTTPClientTransport(
      new URL("/mcp", FABRIC_URL),
      {
        // SDK 2.4.0 swallows HTTP errors on subscription.close(); observe the real response.
        fetch: async (url, init) => {
          const response = await fetch(url, init);
          if (JSON.parse(init.body).method === "notifications/cancelled") {
            cancelResponse = response.clone();
          }
          return response;
        },
        requestInit: {
          headers: { Authorization: `Bearer ${FABRIC_TOKEN}` },
          redirect: "error",
        },
      },
    );
    let subscription;
    try {
      await client.connect(transport, options);
      assert.equal(client.getProtocolEra(), "modern");
      assert.equal(client.getServerVersion().name, "local-fabric");
      assert.equal(client.getServerCapabilities().resources.subscribe, true);
      if (!pass) {
        const { tools } = await client.listTools({}, options);
        assert(tools.some((t) => t.name === "device.get"));
        const { resources } = await client.listResources({}, options);
        assert(resources.some((r) => r.uri === "fabric://status"));
        const status = await read(client, "fabric://status");
        assert(Number.isInteger(status.uptime_s) && status.uptime_s >= 0);
        const result = await client.callTool(
          { name: "device.get", arguments: { device_id } },
          undefined,
          options,
        );
        assert(!result.isError);
        const detail = JSON.parse(result.content[0].text);
        assert.equal(detail.device_id, device_id);
        assert(detail.online && detail.endpoints[2]?.clusters.boolean_state);
        console.log(
          `PASS: SDK discovery, ${tools.length} tools, ${resources.length} resources, status read and device.get`,
        );
      }
      const { value } = await read(client, uri);
      assert.equal(typeof value, "boolean");
      if (!pass) {
        original = value;
      } else {
        assert.equal(
          value,
          !original,
          "new client did not read the changed state",
        );
      }

      const changed = Promise.withResolvers();
      client.setNotificationHandler("notifications/resources/updated", (n) =>
        changed.resolve(n.params.uri),
      );
      subscription = await client.listen(
        { resourceSubscriptions: [uri] },
        options,
      );
      assert.deepEqual(subscription.honoredFilter.resourceSubscriptions, [uri]);
      restore = true;
      await set(!value);
      const timer = new AbortController();
      try {
        const timeout = sleep(8000, null, { signal: timer.signal }).then(() => {
          throw Error("no resource notification");
        });
        assert.equal(await Promise.race([changed.promise, timeout]), uri);
      } finally {
        timer.abort();
      }
      assert.equal((await read(client, uri)).value, !value);
      if (pass) {
        restore = false;
      }
      console.log(
        `PASS: ${pass ? "reconnected" : "initial"} subscription acknowledged, notified and read back ${!value}`,
      );
    } finally {
      try {
        if (subscription) {
          await subscription.close();
          assert.equal(await subscription.closed, "local");
          assert.equal(cancelResponse?.status, 202, "SDK cancellation POST");
          assert.equal(await cancelResponse.text(), "");
        }
      } finally {
        await client.close();
      }
    }
  }
} finally {
  try {
    if (restore) {
      await set(original);
    }
  } finally {
    await pipe.close();
  }
}
