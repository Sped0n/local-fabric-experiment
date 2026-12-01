import assert from "node:assert/strict";
import { vacuumControls } from "../components/http_server/web/devices/types/Vacuum.js";

const modes = [
  { value: 47, label: "Rest", tags: ["idle"] },
  { value: 9, label: "Survey", tags: ["mapping"] },
  { value: 31, label: "Sweep", tags: ["cleaning"] },
];
const commands = { pause: {}, resume: {}, go_home: {} };
function view(state, mode, selected, actions = commands) {
  return vacuumControls(
    {
      rvc_operational_state: {
        properties: { state: { value: state } },
        actions,
      },
      rvc_run_mode: {
        properties: { mode: { value: mode, enum: modes } },
        actions: { set_mode: { arguments: { mode: { enum: modes } } } },
      },
    },
    selected,
  );
}
const idle = view("stopped", 47);
assert.deepEqual(
  idle.tasks.map((x) => x.value),
  [9, 31],
);
assert.deepEqual(idle.primary, {
  label: "Run",
  cluster: "rvc_run_mode",
  action: "set_mode",
  args: { mode: 31 },
});
assert(idle.canGoHome);
assert.equal(view("docked", 47, 9).primary.args.mode, 9);
assert.equal(view("charging", 47, 47).primary.args.mode, 31);
for (const [state, mode, label, action, home] of [
  ["running", 9, "Pause", "pause", true],
  ["paused", 9, "Resume", "resume", true],
  ["seeking_charger", 47, "Pause", "pause", false],
  ["docked", 9, "Resume", "resume", false],
  ["charging", 31, "Resume", "resume", false],
  ["docked", 47, "Run", "set_mode", false],
  ["stopped", 9, "Run", undefined, false],
  ["error", 31, "Run", undefined, false],
  ["emptying_dust_bin", 47, "Run", undefined, false],
  [null, null, "Run", undefined, false],
]) {
  const v = view(state, mode, 9);
  assert.deepEqual(
    [v.primary.label, v.primary.action, v.canGoHome],
    [label, action, home],
  );
}
assert(!view("running", 9, 9, {}).primary.action);
assert(!view("paused", 9, 9, {}).canGoHome);
const limited = vacuumControls({
  rvc_operational_state: {
    properties: { state: { value: "stopped" } },
    actions: commands,
  },
});
assert(!limited.primary.action && limited.canGoHome);
console.log(
  "PASS: RVC task selection, reported states, and advertised commands",
);
