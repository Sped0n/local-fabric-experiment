// Capture the actual board or a local asset preview. No rule saves, pairing, or device commands.
import assert from "node:assert/strict";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
const { WEBDRIVER, FABRIC_URL, FABRIC_TOKEN } = process.env;
const out = process.argv[2];
if (!out || !WEBDRIVER || !FABRIC_URL || !FABRIC_TOKEN)
  throw Error(
    "Set WEBDRIVER, FABRIC_URL and FABRIC_TOKEN and pass a screenshot directory",
  );
await mkdir(out, { recursive: true });
async function driver(
  path,
  body,
  method = body === undefined ? "GET" : "POST",
) {
  const r = await fetch(WEBDRIVER + path, {
    method,
    headers: { "Content-Type": "application/json" },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  const { value } = await r.json();
  if (!r.ok) throw Error(value.message);
  return value;
}
const session = await driver("/session", {
  capabilities: {
    alwaysMatch: {
      browserName: "firefox",
      webSocketUrl: true,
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
const ws = new WebSocket(session.capabilities.webSocketUrl);
const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function until(script) {
  for (let i = 0; i < 100; i++) {
    if (await js(script)) return;
    await wait(100);
  }
  throw Error("Timed out: " + script);
}
async function route(path, selector) {
  await js("location.hash=arguments[0]", path);
  await until(
    `return document.querySelector(${JSON.stringify(selector)})?.checkVisibility()`,
  );
  await js("document.querySelector('main').scrollTop=0");
  await wait(80);
}
async function shot(name) {
  await writeFile(
    join(out, name + ".png"),
    Buffer.from(await cmd("/screenshot"), "base64"),
  );
}
let id = 0;
function bidi(method, params) {
  const seq = ++id;
  return new Promise((resolve, reject) => {
    function receive(event) {
      const r = JSON.parse(event.data);
      if (r.id !== seq) return;
      ws.removeEventListener("message", receive);
      if (r.type === "error") reject(Error(r.message));
      else resolve(r.result);
    }
    ws.addEventListener("message", receive);
    ws.send(JSON.stringify({ id: seq, method, params }));
  });
}
try {
  await new Promise((resolve, reject) => {
    ws.onopen = resolve;
    ws.onerror = reject;
  });
  const {
    contexts: [{ context }],
  } = await bidi("browsingContext.getTree", { maxDepth: 0 });
  await cmd("/url", { url: FABRIC_URL });
  await until("return !!document.forms[0]?.secret");
  await js(
    "const f=document.forms[0];f.secret.value=arguments[0];f.requestSubmit()",
    FABRIC_TOKEN,
  );
  await until(
    `return document.querySelector('a[href="#automation"]') && document.querySelector('.device-card')`,
  );
  for (const [size, width, height] of [
    ["desktop", 1440, 900],
    ["mobile", 390, 820],
  ]) {
    await bidi("browsingContext.setViewport", {
      context,
      viewport: { width, height },
    });
    await until(`return innerWidth===${width}`);
    await route("status", ".system-status");
    await until(
      "return document.querySelector('.system-status .heap-stat span')?.textContent.includes('free')",
    );
    await shot(size + "-system");
    await route("devices", ".device-card");
    await shot(size + "-devices");
    assert(
      await js(
        "return [...document.querySelectorAll('.device-card')].every(c=>c.querySelectorAll('button,input,select').length<=1)",
      ),
      "tile exceeded one quick control",
    );
    const grid = await js(
      `return [...document.querySelectorAll('.device-card')].map(e=>{const r=e.getBoundingClientRect();return [Math.round(r.top),Math.round(r.height),e.scrollWidth-e.clientWidth]})`,
    );
    const rows = new Map();
    for (const [top, h, overflow] of grid) {
      assert(overflow <= 1, "clipped device card");
      if (rows.has(top)) assert(Math.abs(rows.get(top) - h) <= 1, "uneven row");
      rows.set(top, h);
    }
    const device = await js(
      "return (document.querySelector('.tile-icon[data-kind=light]')?.closest('.device-card')??document.querySelector('.device-card')).querySelector('a').hash",
    );
    await route(device, ".device-detail");
    await shot(size + "-detail");
    await route("automation", ".rule-list");
    await shot(size + "-rules");
    const existing = await js(
      "return document.querySelector('.rule-list a')?.hash",
    );
    if (existing) {
      await route(existing, ".editor h1");
      await shot(size + "-saved");
      await route(existing + "/history", ".traces");
      await shot(size + "-history");
    }
    await route("automation/new", ".editor h1");
    await shot(size + "-new");
    assert(
      await js(
        "const b=document.querySelector('.editor .primary').getBoundingClientRect();return b.bottom<=innerHeight && b.top>=0",
      ),
      "Save below fold in blank editor",
    );
    await js(
      "const f=document.querySelector('.editor form');const input=f.querySelector('.title-input input');input.value='Layout preview';input.dispatchEvent(new Event('input',{bubbles:true})); f.reportValidity()",
    );
    await until(
      "return document.querySelector('.when select')?.checkVisibility()",
    );
    await shot(size + "-trigger");
    assert(
      await js(
        "const main=document.querySelector('main');return main.scrollWidth<=main.clientWidth && [...document.querySelectorAll('.rule-row[open] select')].every(e=>e.getBoundingClientRect().right<=innerWidth)",
      ),
      "editor overflow",
    );
    console.log(
      `${size}: ${width}×${height}, ${grid.length} tiles, ${rows.size} aligned rows`,
    );
  }
} finally {
  ws.close();
  await driver(root, undefined, "DELETE");
}
