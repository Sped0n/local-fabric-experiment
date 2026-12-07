// Firefox WebDriver smoke test for the Chipmunk contact + light fixture. Creates a temporary rule.
// Requires a writable fixture command FIFO, and a running geckodriver.
import assert from "node:assert/strict";
import { createClient } from "../components/http_server/web/mcp.js";
import { writeFile } from "node:fs/promises";
const {
  FABRIC_URL: url,
  FABRIC_TOKEN: token,
  FABRIC_PIPE: pipe,
  WEBDRIVER = "http://127.0.0.1:4444",
} = process.env;
if (!url || !token || !pipe) {
  throw Error("Set FABRIC_URL, FABRIC_TOKEN and FABRIC_PIPE");
}
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
async function until(f, label) {
  for (let i = 0; i < 60; i++) {
    if (await f()) {
      return;
    }
    await sleep(250);
  }
  throw Error("timeout: " + label);
}
async function driver(
  path,
  body,
  method = body === undefined ? "GET" : "POST",
) {
  const res = await fetch(WEBDRIVER + path, {
    method,
    headers: { "Content-Type": "application/json" },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  let { value } = await res.json();
  if (!res.ok) {
    throw Error(value.message);
  }
  return value;
}
const mcp = createClient(token, url + "/ui/mcp");
const testTitle = `Browser visual relay ${Date.now()}`;
const testRule = async () =>
  (await mcp.read("fabric://automation/rules")).find(
    (r) => r.title === testTitle,
  );
assert(!(await testRule()), "test title already in use");
const { devices } = await mcp.read("fabric://devices/state");
let sensor, light;
for (const [id, { endpoints }] of Object.entries(devices)) {
  if (endpoints[2]?.clusters.boolean_state) {
    sensor = Number(id);
  }
  const clusters = endpoints[1]?.clusters;
  if (clusters?.on_off && clusters.level_control && !clusters.color_control) {
    light = Number(id);
  }
}
assert(sensor && light, "missing contact + dimmable light");
const initialPower =
  devices[light].endpoints[1].clusters.on_off.properties.on.value;
assert.equal(typeof initialPower, "boolean");
const session = await driver("/session", {
  capabilities: {
    alwaysMatch: {
      browserName: "firefox",
      "moz:firefoxOptions": {
        args: ["-headless"],
        prefs: { "network.proxy.type": 0 },
      },
    },
  },
});
const root = "/session/" + session.sessionId,
  cmd = (path, body) => driver(root + path, body),
  js = (script, ...args) => cmd("/execute/sync", { script, args });
// Multiple user interactions in one WebDriver call still need separate event-loop turns.
function editRule(script, ...args) {
  return js(
    `return (async()=>{const f=document.querySelector('#rules form');const pause=()=>new Promise(resolve=>setTimeout(resolve,0));
 const field=(name,root=f)=>[...root.querySelectorAll('label')].find(l=>l.firstChild.textContent.trim()===name)?.querySelector('select,input,textarea');
 const button=(name,root=f)=>[...root.querySelectorAll('button')].find(b=>b.textContent.trim()===name);
 const reveal=el=>{const panel=el?.closest('details:not([open])');if(panel)panel.querySelector('summary').click();};
 const change=async(el,value,event='change')=>{reveal(el);if(el?.tagName==='SELECT' && ![...el.options].some(o=>o.value===String(value)) && el.closest('.rule-row')){const g=field('Device or source',el.closest('fieldset'));if(g && g!==el){g.value=String(value).split(/[/:]/)[0];g.dispatchEvent(new Event('change',{bubbles:true}));await pause();}}if(!el)throw Error('missing control for '+value);el.value=value;if(el.value!==String(value))throw Error('missing value '+value);el.dispatchEvent(new Event(event,{bubbles:true}));await pause();};
 const click=async el=>{reveal(el);el.click();await pause();};const mode=async(v,accept)=>{const orig=window.confirm;let prompted=false;window.confirm=()=>{prompted=true;return accept;};try{await change(field('Mode'),v);}finally{window.confirm=orig;}if(!prompted)throw Error('missing reset confirmation');};
 ${script}
 })()`,
    ...args,
  );
}
let installed = false;
async function login(remember = false) {
  await cmd("/url", { url });
  await until(() => js("return !!document.forms[0]?.secret"), "login form");
  await js(
    `const f=document.forms[0];
     if (!f?.secret || f.remember.checked) throw Error("expected opt-in login");
     f.secret.value=arguments[0]; f.remember.checked=arguments[1]; f.requestSubmit()`,
    token,
    remember,
  );
  await until(
    () =>
      js(
        `return !!document.querySelector('.device-card') && !!document.querySelector('a[href="#automation"]')`,
      ),
    "device and rule snapshot",
  );
}
async function navigate(page) {
  await js(
    `const menu=document.querySelector('.open-menu');    if(menu.checkVisibility()) { menu.click(); if(!document.querySelector('dialog:modal'))throw Error('drawer did not open'); }
    const link=[...document.querySelectorAll('nav a')].find(a=>a.hash.split('/')[0]==='#'+arguments[0] && a.checkVisibility());
    if(!link)throw Error('missing navigation: '+arguments[0]);link.click()`,
    page,
  );
  const labels = {
    status: "System Status",
    settings: "System Settings",
    automation: "Automation",
    devices: "Devices",
    activity: "Activity",
  };
  await until(
    () =>
      js(
        "return location.hash.split('/')[0]==='#'+arguments[0] && !document.querySelector('dialog[open]') && ([...document.querySelectorAll('h1')].find(h=>h.checkVisibility())?.textContent===arguments[1] || (arguments[0]==='automation' && document.querySelector('.editor')?.checkVisibility()))",
        page,
        labels[page],
      ),
    "navigate to " + page,
  );
  assert(
    await js(
      "const m=document.querySelector('.workspace main');const p=m.querySelector('.page');return p.scrollWidth<=p.clientWidth && m.scrollWidth<=m.clientWidth && document.documentElement.scrollWidth<=innerWidth",
    ),
    "page overflow: " + page,
  );
}
async function openLight() {
  await js(
    "[...document.querySelectorAll('.device-link')].find(a=>a.hash==='#devices/'+arguments[0]).click()",
    light,
  );
  await until(
    () => js("return !!document.querySelector('.device-detail h1')"),
    "selected light",
  );
}
async function reading(expected) {
  return js(
    "const tile=[...document.querySelectorAll('.device-link')].find(a=>a.hash==='#devices/'+arguments[0])?.parentElement;return (document.querySelector('.device-detail .power')??tile?.querySelector('.power'))?.getAttribute('aria-pressed')===arguments[1]",
    light,
    String(expected),
  );
}
try {
  await login();
  await cmd("/refresh", {});
  await until(
    () => js("return !!document.querySelector('.device-card')"),
    "tab login survives refresh",
  );
  await cmd("/window/rect", { width: 390, height: 820 });
  for (const page of [
    "status",
    "settings",
    "activity",
    "automation",
    "devices",
  ]) {
    await navigate(page);
  }
  await cmd("/window/rect", { width: 1280, height: 850 });
  await js(`document.querySelector('[aria-label="Collapse sidebar"]').click()`);
  await js(`document.querySelector('[aria-label="Expand sidebar"]').click()`);
  await navigate("status");
  assert.match(
    await js("return document.querySelector('.system-status').innerText"),
    /KiB/,
  );
  const uptime = () =>
    js(
      "return [...document.querySelectorAll('.info dt')].find(x=>x.textContent==='Uptime').nextElementSibling.textContent",
    );
  const start = await uptime();
  await until(
    async () => (await uptime()) !== start,
    "status automatically sampled",
  );
  await navigate("devices");
  assert(
    await js(
      "return getComputedStyle(document.querySelector('.device-grid')).gridTemplateColumns.split(' ').length>=2",
    ),
    "desktop device grid",
  );
  await cmd("/window/rect", { width: 390, height: 820 });
  const tile = (body) =>
    js(
      "const tile=[...document.querySelectorAll('.device-link')].find(a=>a.hash==='#devices/'+arguments[0]).parentElement;" +
        body,
      light,
    );
  if (!initialPower) {
    await tile("tile.querySelector('.power').click()");
  }
  await until(() => reading(true), "grid power on");
  await openLight();
  const slider = () =>
    js(
      "return document.querySelector('.device-detail input[aria-label=Brightness]').valueAsNumber",
    );
  const brightness = await slider(),
    target = brightness > 50 ? 35 : 70;
  const level = (v) =>
    js(
      "const s=document.querySelector('.device-detail input[aria-label=Brightness]');s.value=arguments[0];s.dispatchEvent(new Event('change',{bubbles:true}))",
      v,
    );
  try {
    await level(target);
    await until(async () => (await slider()) === target, "reported brightness");
  } finally {
    await level(brightness);
  }
  await until(
    async () => (await slider()) === brightness,
    "restored brightness",
  );
  await js("document.querySelector('.device-detail .power').click()");
  await until(() => reading(false), "detail power off");
  await until(
    () =>
      js(
        "const rows=[...document.querySelectorAll('.device-detail .history li')];return rows.length>0 && rows.every(x=>x.querySelector('small')?.textContent.startsWith('#'+arguments[0]+'/'))",
        light,
      ),
    "device-scoped activity",
  );
  await cmd("/window/rect", { width: 1280, height: 850 });
  const first = await cmd("/window");
  const second = await cmd("/window/new", { type: "tab" });
  await cmd("/window", { handle: second.handle });
  await login(true);
  const fresh = await cmd("/window/new", { type: "tab" });
  await cmd("/window", { handle: fresh.handle });
  await cmd("/url", { url });
  await until(
    () => js('return !!document.querySelector(".device-card")'),
    "remembered login in a new tab",
  );
  await driver(root + "/window", undefined, "DELETE");
  await cmd("/window", { handle: second.handle });
  await openLight();
  // Select the disposable light by ID. A metadata notification updates another tab without discarding its draft.
  const cardJs = (body, ...args) =>
    js(
      "const card=[...document.querySelectorAll('article')].find(a=>a.querySelector('.view-header p')?.textContent.startsWith('#'+arguments[0]+' ·'));" +
        body,
      light,
      ...args,
    );
  const original = (await mcp.read("fabric://devices/metadata")).devices[light];
  assert.deepEqual(Object.keys(original).sort(), ["name", "room", "type"]);
  const state = (await mcp.read("fabric://devices/state")).devices[light];
  assert.deepEqual(Object.keys(state).sort(), ["endpoints", "online"]);
  const suffix = Date.now().toString(36),
    name = "Fixture " + suffix,
    room = "Room " + suffix;
  try {
    await cardJs("card.querySelector('.manage-device summary').click()");
    await cardJs(
      "[...card.querySelectorAll('button')].find(b=>b.textContent.trim()==='Edit name & room').click()",
    );
    await cardJs(
      "card.querySelector('input[name=name]').value='unsaved draft'",
    );
    await cmd("/window", { handle: first });
    await cardJs("card.querySelector('.manage-device summary').click()");
    await cardJs(
      "[...card.querySelectorAll('button')].find(b=>b.textContent.trim()==='Edit name & room').click()",
    );
    await cardJs(
      "const f=card.querySelector('input[name=name]').form;f.elements.name.value=arguments[1];f.elements.room.value=arguments[2];f.requestSubmit()",
      name,
      room,
    );
    await cmd("/window", { handle: second.handle });
    await until(
      () =>
        cardJs(
          "return card.querySelector('h1').textContent.includes(arguments[1]) && card.querySelector('.view-header p').textContent.includes(arguments[2])",
          name,
          room,
        ),
      "metadata rename and move in second tab",
    );
    assert.equal(
      await cardJs("return card.querySelector('input[name=name]').value"),
      "unsaved draft",
    );
    await js("document.querySelector('.device-detail > a').click()");
    await js(
      "[...document.querySelectorAll('.rooms button')].find(b=>b.textContent===arguments[0]).click()",
      room,
    );
    await until(
      () => js("return document.querySelectorAll('.device-card').length===1"),
      "room filter",
    );
    await openLight();
  } finally {
    const current = (await mcp.read("fabric://devices/metadata")).devices[
      light
    ];
    if (current?.name === name && current.room === room) {
      await mcp.call("device.set_identity", {
        device_id: light,
        name: original.name,
        room: original.room,
      });
    }
  }
  await until(
    () =>
      cardJs(
        "return card.querySelector('h1').textContent.includes(arguments[1])",
        original.name,
      ),
    "restored fixture identity",
  );
  await writeFile(
    pipe,
    '{"Name":"SetBooleanState","EndpointId":2,"NewState":false}\n',
  );
  await js("document.querySelector('.device-detail > a').click()");
  await until(
    () => js("return !!document.querySelector('.room-section')"),
    "back to rooms",
  );
  await js("document.querySelector('#device-browser .primary-link').click()");
  const { membership } = await mcp.read("fabric://status");
  await until(
    () =>
      js(
        "return [...document.querySelectorAll('.page-body p')].some(p=>p.textContent==='Board membership: '+arguments[0])",
        membership,
      ),
    "board-wide membership shown separately",
  );
  await js(
    `document.querySelector('.page-body > section a[href="#devices"]').click()`,
  );
  await until(() => reading(false), "pairing return to room controls");
  await cmd("/window", { handle: first });
  await until(() => reading(false), "first tab light off");
  await js("document.querySelector('.device-detail .view-header a').click()");
  await until(
    () => js("return !!document.querySelector('#rules form')"),
    "create from device",
  );
  await editRule(
    `if(field('Device or source').value!==String(arguments[0]))throw Error('missing device context');await change(field('Title'),arguments[1],'input');`,
    light,
    testTitle,
  );
  await navigate("activity");
  await navigate("automation");
  const watchPath = (cluster, prop) =>
    Object.entries(devices).flatMap(([id, d]) =>
      Object.entries(d.endpoints)
        .filter(([, ep]) => ep.clusters[cluster]?.properties?.[prop])
        .map(([ep]) => [id, ep, cluster, prop].join("/")),
    )[0];
  await editRule(
    `if(field('Title').value!==arguments[4])throw Error('draft lost on navigation');const source=field('Trigger');await change(source,arguments[0]+'/2/boolean_state/state');
    if(field('Operator',source.closest('fieldset')).value!=='changes')throw Error('wrong trigger default');
    await click(button('Add condition'));const condition=field('Condition'),row=condition.closest('fieldset');
    const lux=arguments[2],enumMode=arguments[3];
    if(lux&&enumMode){await change(condition,lux);const num=row.querySelector('input[type=number]');if(num.step!=='1'||num.min!=='0')throw Error('wrong lux schema');await change(condition,enumMode);if(row.querySelector('input')||![...row.querySelectorAll('option')].some(o=>o.textContent==='Cleaning'&&o.value==='1'))throw Error('missing numeric enum choices');}
    await change(condition,arguments[0]+'/2/boolean_state/state');
    const add=async path=>{await click(button('Add condition'));const row=[...f.querySelectorAll('.conditions .rule-row fieldset')].at(-1);await change(field('And condition',row),path);return row};
    await change(field('Operator',await add(arguments[1]+'/1/on_off/on')),'false');const level=await add(arguments[1]+'/1/level_control/level_percent');await change(field('Operator',level),'>=');await change(level.querySelector('input'),'0','input');
    await change(field('Action'),arguments[1]+'/1/on_off/set');await change(f.elements.on,'true','input');f.requestSubmit();`,
    sensor,
    light,
    watchPath("illuminance_measurement", "illuminance_lux") ?? null,
    watchPath("rvc_run_mode", "mode") ?? null,
    testTitle,
  );
  await until(async () => Boolean(await testRule()), "visual rule saved");
  installed = true;
  const saved = await testRule();
  assert.deepEqual(
    saved.editor.conditions.map((c) => c.op),
    ["true", "false", ">="],
  );
  assert.equal(saved.editor.action.arguments.on, true);
  assert.equal(saved.when[0].property, "state");
  assert.match(saved.source, /matter\.invoke_action/);
  // An invalid source cannot replace a valid rule; the board compiles, but never executes on save.
  await assert.rejects(
    mcp.call("rule.update", {
      rule_id: saved.rule_id,
      revision: saved.revision,
      definition: { enabled: true, when: saved.when, source: "not Lua !" },
    }),
  );
  await editRule(
    `await mode('raw',false);if(field('Mode').value!=='visual')throw Error('lost draft');await mode('raw',true);if(f.querySelector('textarea')?.value!==''||f.querySelector('[data-then-step]'))throw Error('raw mode retained visual selectors');`,
  );
  await sleep(500);
  await writeFile(
    pipe,
    '{"Name":"SetBooleanState","EndpointId":2,"NewState":true}\n',
  );
  await navigate("devices");
  await until(() => reading(true), "first tab observed light on");
  await cmd("/window", { handle: second.handle });
  await until(() => reading(true), "second tab observed light on");
  // The unsaved switch to raw did not stop the visual rule. Save a self-contained
  // falling-edge rule and verify its Matter action through the other browser.
  await cmd("/window", { handle: first });
  await navigate("automation");
  const source = `if event.current or not matter.get_property(${light}, 1, "on_off", "on") then return end
    matter.invoke_action(${light}, 1, "on_off", "set", {on=false})`;
  await editRule(
    `await change(field('Watched input'),arguments[1]+'/2/boolean_state/state');await change(f.querySelector('textarea'),arguments[0],'input');f.requestSubmit();`,
    source,
    sensor,
  );
  await until(
    async () => (await testRule())?.source === source,
    "raw rule saved",
  );
  const raw = await testRule();
  assert(!raw.editor);
  assert.equal(raw.when.device, sensor);
  assert(
    !(
      "trigger" in raw ||
      "action" in raw ||
      "conditions" in raw ||
      "generated" in raw
    ),
  );
  await sleep(400);
  await writeFile(
    pipe,
    '{"Name":"SetBooleanState","EndpointId":2,"NewState":false}\n',
  );
  await cmd("/window", { handle: second.handle });
  await until(() => reading(false), "raw Lua turned off light");
  await cmd("/window", { handle: first });
  await editRule(
    `await mode('visual',true);await change(field('Trigger'),arguments[0]+'/2/boolean_state/state');await click(button('Add trigger'));await change(field('Or trigger'),'clock:minute');
  await click(button('Add condition'));await change(field('Condition'),arguments[0]+'/2/boolean_state/state');await click(button('Add condition'));await change(field('And condition'),'clock:minute');
  await change(field('From'),'00:00','input');await change(field('Until'),'00:00','input');const target=arguments[1]+'/1/on_off/set';await change(field('Action'),target);await change(f.querySelector('[data-then-step]').elements.on,'true','input');
  const append=async key=>{await click(button('Add action'));const row=[...f.querySelectorAll('[data-then-step]')].at(-1);await change(field('Action',row),key);return row;};await append('delay');await change((await append(target)).elements.on,'false','input');const note=await append('hook:demo.enqueue_note');if(!note.textContent.includes('Queue a text note'))throw Error('missing action description');await change(note.elements.text,'browser-hook-e2e','input');f.requestSubmit();`,
    sensor,
    light,
  );
  await until(
    async () => Array.isArray((await testRule())?.when),
    "compound visual rule saved",
  );
  const compound = await testRule();
  assert.deepEqual(compound.when[1], { name: "t2", clock: "minute" });
  assert.deepEqual(compound.editor.conditions[1], {
    clock: "minute",
    start: 0,
    end: 1440,
  });
  assert.deepEqual(
    compound.editor.action.map(
      (a) => a.delay_s ?? a.arguments.on ?? a.arguments.text,
    ),
    [true, 1, false, "browser-hook-e2e"],
  );
  assert.equal(compound.editor.action[3].hook, "demo.enqueue_note");
  await js(
    "document.querySelector('.advanced summary').click(); document.querySelector('.advanced a').click()",
  );
  await until(
    () => js("return !!document.querySelector('#rules .traces ul')"),
    "live traces opened",
  );
  await sleep(400);
  await writeFile(
    pipe,
    '{"Name":"SetBooleanState","EndpointId":2,"NewState":true}\n',
  );
  await cmd("/window", { handle: second.handle });
  await until(
    () => reading(true),
    "visual property plus minute rule turned on light",
  );
  await until(() => reading(false), "delayed OFF reported by Matter peer");
  await navigate("activity");
  await until(
    () =>
      js(
        "return [...document.querySelectorAll('#activity-feed li')].filter(e=>e.querySelector('small')?.textContent.startsWith('#'+arguments[0]+'/1 ·') && e.title==='on_off.on').slice(0,2).map(e=>e.querySelector('strong').textContent).join(',') === 'Off,On'",
        light,
      ),
    "reported light transitions visible separately from rule traces",
  );
  await until(
    async () =>
      (await mcp.read("fabric://automation/traces")).finished.some(
        (r) => r.rule_id === compound.rule_id && r.outcome === "completed",
      ),
    "last command acknowledged",
  );
  await cmd("/window", { handle: first });
  const feed = await mcp.read("fabric://automation/traces");
  const latest = feed.finished.find(
    (r) => r.rule_id === compound.rule_id && r.outcome === "completed",
  );
  assert(latest);
  assert(latest.elapsed_ms >= 1000);
  assert.match(latest.trigger, /boolean_state.state: false → true/);
  assert(!JSON.stringify(latest).includes("browser-hook-e2e"));
  await until(
    () =>
      js(
        "return [...document.querySelectorAll('#rules .traces li')].some(r=>r.textContent.trim().startsWith('Trace #'+arguments[0]+' ·') && r.textContent.includes('false → true'))",
        latest.id,
      ),
    "terminal trace delivered to open viewer",
  );

  await js("document.querySelector('.traces .back-link').click()");
  await until(
    () => js("return document.querySelector('.editor')?.checkVisibility()"),
    "return from traces",
  );
  await editRule(
    `const c=f.querySelector('.conditions');await change(field('Schedule',c),'at');await change(field('Time',c),'18:00','input');for(const day of ['Mon','Thu','Fri','Sat','Sun'])await click(button(day,c));
  const days=[...f.querySelectorAll('.conditions .days button')];if(days.map(b=>b.getAttribute('aria-pressed')).join(',')!=='false,true,true,false,false,false,false')throw Error('weekday toggle states do not match Tue/Wed');
  if(getComputedStyle(button('Tue',c)).backgroundColor===getComputedStyle(button('Mon',c)).backgroundColor)throw Error('selected weekday not visibly distinguished');f.requestSubmit();`,
  );
  await until(
    async () => (await testRule())?.editor?.conditions?.[1]?.at === 1080,
    "At rule saved",
  );
  assert.deepEqual((await testRule()).editor.conditions[1], {
    clock: "minute",
    at: 1080,
    weekdays: [2, 3],
  });
  await editRule(
    `await mode('raw',true);await change(field('Watched input'),'clock:minute');await change(field('Name in Lua'),'now','input');await change(f.querySelector('textarea'),'return event.current.now.minute','input');f.requestSubmit();`,
  );
  await until(
    async () =>
      (await testRule())?.source === "return event.current.now.minute",
    "raw clock rule saved",
  );
  assert.deepEqual((await testRule()).when, [{ name: "now", clock: "minute" }]);
  await navigate("automation");
  await js("document.querySelector('.rule-list a').click()");
  await until(
    () => js("return !!document.querySelector('#rules .editor')"),
    "opened another rule",
  );
  await js(
    "document.querySelector('.advanced summary').click();document.querySelector('.advanced a').click()",
  );
  await until(
    () =>
      js(
        "const list=document.querySelector('.traces ul');return list && !list.textContent.includes('Loading') && !list.textContent.includes('Trace #'+arguments[0]+' ·')",
        latest.id,
      ),
    "another rule excludes fixture trace",
  );
  await navigate("automation");
  await js(
    "document.querySelector('.view-actions a[href=\"#automation/traces\"]').click()",
  );
  await until(
    () =>
      js(
        "return document.querySelector('.traces ul')?.textContent.includes('Trace #'+arguments[0]+' ·')",
        latest.id,
      ),
    "global traces include fixture trace",
  );
  console.log(
    "PASS: cross-tab metadata, live automation, device activity and filtered terminal traces",
  );
} finally {
  await driver(root, undefined, "DELETE");
  if (installed) {
    {
      const r = await testRule();
      if (r) {
        await mcp.call("rule.remove", {
          rule_id: r.rule_id,
          revision: r.revision,
        });
      }
    }
    await writeFile(
      pipe,
      '{"Name":"SetBooleanState","EndpointId":2,"NewState":false}\n',
    );
  }
  if (
    (await mcp.read("fabric://devices/state")).devices[light]?.endpoints[1]
      ?.clusters.on_off.properties.on.value !== initialPower
  ) {
    await mcp.call("device.invoke", {
      device_id: light,
      endpoint_id: 1,
      cluster: "on_off",
      action: "set",
      arguments: { on: initialPower },
    });
  }
}
