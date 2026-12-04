// Capture the actual board or a local asset preview. No rule saves, pairing, or device commands.
import assert from "node:assert/strict";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
const { WEBDRIVER, FABRIC_URL, FABRIC_TOKEN } = process.env;
const out = process.argv[2];
if (!out || !WEBDRIVER || !FABRIC_URL || !FABRIC_TOKEN) {
  throw Error(
    "Set WEBDRIVER, FABRIC_URL and FABRIC_TOKEN and pass a screenshot directory",
  );
}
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
  if (!r.ok) {
    throw Error(value.message);
  }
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
    if (await js(script)) {
      return;
    }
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
      if (r.id !== seq) {
        return;
      }
      ws.removeEventListener("message", receive);
      if (r.type === "error") {
        reject(Error(r.message));
      } else {
        resolve(r.result);
      }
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
  await route("activity", "#activity-feed");
  await until("return !document.querySelector('#activity-feed li')?.textContent.includes('Loading…')");
  const activityTarget = await js(`
    const paired = new Set([...document.querySelectorAll('.device-link')].map(a => a.hash));
    for (const row of document.querySelectorAll('#activity-feed li:has(small)')) {
      const id = row.querySelector('small').textContent.split('/')[0].slice(1);
      const hash = '#devices/' + id, link = row.querySelector('a');
      if (paired.has(hash) ? link?.hash !== hash : link || !row.textContent.includes('Device #' + id + ' (removed)'))
        throw Error('Incorrect activity link for device #' + id);
    }
    const first = document.querySelector('#activity-feed a');
    if (first) { first.click(); return first.hash; }
  `);
  if (activityTarget) {
    await until("return !!document.querySelector('.device-detail h1')");
    assert.equal(await js("return location.hash"), activityTarget);
    assert.match(
      await js("return document.querySelector('.device-detail header p').textContent"),
      new RegExp("^#" + activityTarget.split("/")[1] + " ·"),
    );
  }
  for (const [size, width, height] of [
    ["desktop", 1440, 900],
    ["compact-desktop", 1200, 820],
    ["mobile", 390, 820],
  ]) {
    await bidi("browsingContext.setViewport", {
      context,
      viewport: { width, height },
    });
    await until(`return innerWidth===${width}`);
    if (size !== "compact-desktop") {
      await route("status", ".system-status");
      await until(
        "return document.querySelector('.system-status .heap-stat span')?.textContent.includes('free')",
      );
      await shot(size + "-system");
    }
    await route("devices", ".device-card");
    await until(
      "return !!document.querySelector('.device-card button:not(:disabled)')",
    );
    await shot(size + "-devices");
    assert(
      await js(
        "return [...document.querySelectorAll('.device-card')].every(c=>c.querySelectorAll('button,input,select').length<=1)",
      ),
      "tile exceeded one quick control",
    );
    const grid = await js(
      `return [...document.querySelectorAll('.device-card')].map(e=>{
        const box=e.getBoundingClientRect();
        const action=e.querySelector('button,.tile-chevron').getBoundingClientRect();
        const status=e.querySelector('.tile-status').getBoundingClientRect();
        const face=e.querySelector('.tile-action span,.tile-chevron svg').getBoundingClientRect();
        return {width:box.width,height:box.height,slot:action.width,inset:box.right-face.right,
          fits:e.scrollWidth<=e.clientWidth+1 && status.right<=action.left+1};
      })`,
    );
    for (const card of grid) {
      assert(card.fits, "clipped card or connectivity label");
      for (const dimension of ["width", "height", "slot", "inset"]) {
        assert(
          Math.abs(card[dimension] - grid[0][dimension]) <= 1,
          "inconsistent card " + dimension + " across device groups",
        );
      }
    }
    console.log(
      `${size}: ${width}×${height}, ${grid.length} uniform device cards`,
    );
    if (size === "compact-desktop") {
      continue;
    }
    const device = await js(
      "return (document.querySelector('.tile-icon[data-type=light]')?.closest('.device-card')??document.querySelector('.device-card')).querySelector('a').hash",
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
      "return document.querySelector('.triggers select')?.checkVisibility()",
    );
    await shot(size + "-watch");
    assert(
      await js(
        "const main=document.querySelector('main');return main.scrollWidth<=main.clientWidth && [...document.querySelectorAll('.rule-row[open] select')].every(e=>e.getBoundingClientRect().right<=innerWidth)",
      ),
      "editor overflow",
    );
    const sections = () =>
      js(
        "return [...document.querySelectorAll('.editor form > fieldset > legend')].map(e=>e.textContent)",
      );
    assert.deepEqual(await sections(), ["Trigger", "Conditions", "Then", "Otherwise"]);
    await js("document.querySelector('.conditions .add-row').click()");
    await until(
      "return !!document.querySelector('.conditions .rule-row[open]')",
    );
    await js(
      "const s=document.querySelector('.conditions details[open] select');s.value='clock';s.dispatchEvent(new Event('change',{bubbles:true}))",
    );
    await until(
      "return document.querySelector('.conditions .rule-row[open] summary')?.textContent.includes('Local clock')",
    );
    await js(
      "document.querySelector('.conditions details[open] summary').click()",
    );
    await shot(size + "-condition");
    await js("document.querySelector('.conditions .add-row').click()");
    await until(`return document.querySelector('[aria-label="Condition mode"]')?.value === 'all'`);
    await js(`const mode=document.querySelector('[aria-label="Condition mode"]');mode.value='any';mode.dispatchEvent(new Event('change',{bubbles:true}))`);
    await until("return document.querySelector('.conditions .rule-row[open]')?.textContent.includes('Or condition')");
    await js("document.querySelector('.conditions .rule-entry:last-of-type button.remove-row').click()");
    await until(`return !document.querySelector('[aria-label="Condition mode"]')`);
    const remove = await js(
      "return document.querySelector('.conditions button[aria-label=\"Remove condition\"]')",
    );
    // Activate the collapsed row's button by keyboard, not its disclosure control.
    await cmd("/element/" + Object.values(remove)[0] + "/value", {
      text: "\uE007",
    });
    await until(
      "return !document.querySelector('.conditions details') && document.querySelector('.conditions legend')?.checkVisibility() && document.activeElement===document.querySelector('.conditions .add-row')",
    );
  }
} finally {
  ws.close();
  await driver(root, undefined, "DELETE");
}
