import assert from "node:assert/strict";
import {
  deviceType,
  tileView,
} from "../components/http_server/web/devices/types/index.js";
const endpoint = (
  on,
  actions = { set: { arguments: { on: { type: "boolean" } } } },
) => ({ clusters: { on_off: { properties: { on: { value: on } }, actions } } });
const type = deviceType("light");
assert.deepEqual(tileView(type, { 1: endpoint(false), 2: endpoint(true) }), {
  summary: "1 of 2 on",
});
assert.deepEqual(tileView(type, { 1: endpoint(null), 2: endpoint(true) }), {
  summary: "2 endpoints",
});
assert.deepEqual(tileView(type, { 3: endpoint(false) }).quick.args, {
  on: true,
});
assert.equal(tileView(type, { 3: endpoint(false) }).ep, "3");
assert(!tileView(type, { 3: endpoint(null) }).quick);
assert(!tileView(type, { 3: endpoint(true, {}) }).quick);
assert(!tileView(deviceType("future"), { 3: endpoint(true) }).quick);
console.log(
  "PASS: tile actions require a single endpoint, a known state and an advertised command",
);
