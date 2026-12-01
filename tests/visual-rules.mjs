import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { savedRule } from "../components/http_server/web/rules/compile.js";

const path = {
    device: 12,
    endpoint: 2,
    cluster: "boolean_state",
    property: "state",
  },
  pressure = {
    device: 12,
    endpoint: 1,
    cluster: "pressure_measurement",
    property: "pressure_hpa",
  },
  lock = { ...path, type: "boolean", op: "true" },
  clock = { name: "clock", clock: "minute" },
  hours = { clock: "minute", start: 1200, end: 1440, weekdays: [5] },
  props = [
    { ...path, meta: { type: "boolean" } },
    { ...pressure, meta: { type: "number", step: 1 } },
  ],
  lamp = { device: 13, endpoint: 1, cluster: "on_off", name: "set" },
  actions = [
    { ...lamp, meta: { arguments: { on: { type: "boolean" } } } },
    { native: "demo.note", meta: { arguments: { text: { type: "string" } } } },
  ];
const message = 'quoted "note"\nwith \\ and control ' + String.fromCharCode(0);
const draft = {
  mode: "visual",
  title: "Evening lock",
  enabled: true,
  when: [{ ...path, name: "lock" }, clock],
  conditions: [lock, hours],
  action: [
    { ...lamp, arguments: { on: true } },
    { delay_s: 1 },
    { native: "demo.note", arguments: { text: message } },
  ],
};
const save = (change = {}) =>
  savedRule({ ...draft, ...change }, props, actions);
const saved = save();
assert.deepEqual(saved.when, draft.when);
assert.deepEqual(saved.editor, {
  conditions: draft.conditions,
  action: draft.action,
});
assert.deepEqual(save({ ...saved.editor, when: saved.when }), saved);
const bytes = Buffer.byteLength(JSON.stringify(saved));
assert(bytes <= 3072);
for (const change of [
  { when: [] },
  { when: [...draft.when, { ...clock, name: "t" }] },
  { when: [{ ...path, name: "clock" }, clock] },
  { when: { ...path, device: 123 } },
  { conditions: [{ ...lock, op: "changes" }] },
  { conditions: [{ ...hours, weekdays: [] }] },
  { conditions: [{ ...hours, end: 400 }] },
  { action: { ...lamp, arguments: { on: 1 } } },
])
  assert.throws(() => save(change));
const body = (name, change) =>
  "local function " + name + "()\n" + save(change).source + "\nend";
const lua = `local function run(fn)
 local log={}; matter.invoke_action=function(d,e,c,n,a) assert(d==13 and e==1 and c=="on_off" and n=="set" and a.on);table.insert(log,"lamp") end
 automation.invoke_local=function(n,a) assert(n=="demo.note" and a.text=='quoted "note"\\nwith \\\\ and control '..string.char(0));table.insert(log,"note") end
 automation.delay=function(s) assert(s==1);table.insert(log,"delay") end
 automation.skip=function(reason,observed) error({reason=reason,observed=observed}) end
 local ok,err=pcall(fn);if not ok then assert(type(err)=="table" and #log==0);return err.reason,err.observed end
 return table.concat(log,",") end
 automation={};matter={};local all="lamp,delay,note"
 local function time(h,m) return {weekday=5,hour=h,minute=m} end
 ${body("both", {})}
 event={current={lock=true, clock=time(20,0)}};assert(run(both)==all);event.current.clock=time(20,1);assert(run(both)==all);
 event.current.lock=false;local msg,v=run(both);assert(msg:match("boolean_state.state") and v==false);event.current.lock=true;event.current.clock=time(19,59);assert(run(both):match("Outside"))
 ${body("any", { conditions: [] })}
 event.current={lock=false,clock=time(1,0)};assert(run(any)==all);event.current.lock=true;assert(run(any)==all)
 ${body("lock_only", { when: path })}
 event.current=true;automation.local_time=function() return nil end;assert(run(lock_only):match("Outside"));automation.local_time=function()return time(22,0)end;assert(run(lock_only)==all)
 ${body("clock_only", { when: [clock], conditions: [lock, { clock: "minute", at: 1200, weekdays: [5] }] })}
 matter.get_property=function(d,e,c,p) assert(d==12 and e==2 and c=="boolean_state" and p=="state");return true end;event.current={clock=time(20,0)};assert(run(clock_only)==all);event.current.clock=time(20,1);assert(run(clock_only):match("Outside"))
 ${body("above", { when: pressure, conditions: [{ ...pressure, type: "number", op: ">", value: 1000 }] })}
 event.current=1001;assert(run(above)==all);event.current=1002;assert(run(above)==all);
`;
execFileSync(process.env.LUA || "lua", ["-"], {
  input: lua,
  stdio: ["pipe", "inherit", "inherit"],
});
console.log(
  "PASS: any watch wakes, repeated ticks and passing states, watched snapshots, unwatched conditions, Lua actions and editor round-trip (" +
    bytes +
    "/3072 bytes)",
);
