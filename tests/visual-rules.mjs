import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { restoreSteps, savedRule } from "../components/http_server/web/automation/compile.js";

const door = {
    device: 7,
    endpoint: 2,
    cluster: "boolean_state",
    property: "state",
  },
  hot = { weather: "temperature_c", type: "number", op: ">", value: 28 },
  air = { weather: "us_aqi", type: "number", op: "<", value: 100 },
  clock = { clock: "minute", at: 1080, weekdays: [5] },
  props = [
    { ...door, meta: { type: "boolean" } },
    ...[hot, air].map(({ weather }) => ({ weather, meta: { type: "number" } })),
  ],
  lamp = { device: 13, endpoint: 1, cluster: "on_off", name: "set" },
  note = 'quoted "note"\nwith \\ and control ' + String.fromCharCode(0),
  actions = [
    { ...lamp, meta: { arguments: { on: { type: "boolean" } } } },
    {
      hook: "demo.note",
      meta: { arguments: { text: { type: "string" }, value: { type: "float" } } },
    },
  ],
  draft = {
    mode: "visual",
    title: "Ventilation",
    enabled: true,
    triggers: [hot, clock],
    conditions: [{ ...door, type: "boolean", op: "false" }, air],
    action: [
      { ...lamp, arguments: { on: true } },
      { delay_s: 1 },
      { hook: "demo.note", arguments: { text: note, value: 2.5 } },
    ],
    otherwise: [{ ...lamp, arguments: { on: false } }],
  },
  save = (change = {}) => savedRule({ ...draft, ...change }, props, actions),
  saved = save();
assert.deepEqual(saved.when, [
  { weather: "temperature_c", name: "t1" },
  { clock: "minute", name: "t2" },
]);
assert.equal(saved.independent, true);
assert.deepEqual(save(saved.editor), saved);
assert.deepEqual(
  save({ action: restoreSteps([draft.action[0], draft.action[1], { native: "demo.note", arguments: draft.action[2].arguments }]) }),
  saved,
);
assert.deepEqual(save({ conditionMode: "all" }), saved);
const any = save({ conditionMode: "any" });
assert.equal(any.editor.conditionMode, "any");
assert.deepEqual(save(any.editor), any);
assert.deepEqual(any.when, saved.when);
assert.equal(save({ triggers: [hot, { ...hot, op: "<" }] }).when.length, 1);
for (const change of [
  { conditionMode: "none" },
  { triggers: [] },
  { triggers: [{ ...hot, weather: "bogus" }] },
  { conditions: [{ ...clock, weekdays: [] }] },
  { conditions: [], otherwise: draft.otherwise },
  { action: { ...lamp, arguments: { on: 1 } } },
  { triggers: Array(5).fill(hot) },
  { action: Array(9).fill(draft.action[0]) },
]) {
  assert.throws(() => save(change));
}
const simple = save({
  triggers: [{ ...door, op: "changes" }],
  conditions: [],
  otherwise: [],
});
const lua = `automation={};matter={};local pass="on,delay,note";local door=false;local aqi=40
matter.get_property=function(d,e,c,p) assert(d==7 and e==2 and c=='boolean_state' and p=='state');return door end
automation.weather=function(key) assert(key=='us_aqi');return aqi end
local function run(fn,prev,cur)
 local log={};event={previous=prev,current=cur}
 matter.invoke_action=function(d,e,c,n,a) assert(d==13 and e==1 and c=='on_off' and n=='set');table.insert(log,a.on and 'on' or 'off') end
 automation.call=function(n,a) assert(n=='demo.note' and a.value==2.5 and a.text=='quoted "note"\\nwith \\\\ and control '..string.char(0));table.insert(log,'note') end
 automation.delay=function(s)assert(s==1);table.insert(log,'delay')end
 automation.skip=function(reason) error({reason}) end
 local ok,msg=pcall(fn);if not ok then assert(type(msg)=='table' and #log==0);return msg[1] end
 return table.concat(log,',') end
local function both()\n${saved.source}\nend
local function any()\n${any.source}\nend
local function any_without_else()\n${save({ conditionMode: "any", otherwise: [] }).source}\nend
local function simple()\n${simple.source}\nend
local function time(h,m)return {weekday=5,hour=h,minute=m}end
assert(run(both,{},{t1=29})=='') -- first observation or first reading in a new city
assert(run(both,{t1=28},{t1=29})==pass);assert(run(both,{t1=29},{t1=30})=='');assert(run(both,{t1=29},{t1=29})=='')
assert(run(both,{t2=time(17,59)},{t2=time(18,0)})==pass) -- no weather baseline required
assert(run(both,{t1=27,t2=time(17,59)},{t1=29,t2=time(18,0)})==pass) -- one run for two triggers
assert(run(both,{t2=time(18,0)},{t2=time(18,1)})=='');door=true;assert(run(both,{t1=27},{t1=29})=='off')
aqi=nil;assert(run(both,{t1=27},{t1=29})=='Condition unavailable');assert(run(both,{t1=29},{t1=30})=='')
local prev,cur={t1=27},{t1=29}
for _,case in ipairs({
 {false,40,pass}, {false,120,pass}, {false,nil,pass},
 {true,40,pass}, {true,120,'off'}, {true,nil,'Condition unavailable'},
 {nil,40,pass}, {nil,120,'Condition unavailable'}, {nil,nil,'Condition unavailable'},
}) do
 door,aqi=case[1],case[2];assert(run(any,prev,cur)==case[3]);
 assert(run(any_without_else,prev,cur)==(case[3]=='off' and 'No condition matched' or case[3]))
end
assert(run(simple,{t1=false},{t1=true})==pass);assert(run(simple,{t1=true},{t1=false})==pass)
`;
execFileSync(process.env.LUA || "lua", ["-"], {
  input: lua,
  stdio: ["pipe", "inherit", "inherit"],
});
console.log(
  `PASS: independent triggers, AND/OR conditions, branches, unknown values, ordered actions and editor round-trip (${Buffer.byteLength(JSON.stringify(saved))}/3072 bytes)`,
);
