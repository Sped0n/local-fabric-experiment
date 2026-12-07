import { render } from "@solidjs/web";
import { For, Show, createSignal } from "solid-js";
import {
  attempt,
  clearToken,
  connect,
  link,
  login,
  matterNodes,
  mcp,
  notice,
  setNotice,
  status,
  token,
} from "./connection.js";
import { DevicePanel } from "./devices/DevicePanel.jsx";
import { DeviceActivity } from "./DeviceActivity.jsx";
import { StatusPage } from "./StatusPage.jsx";
import { Shell } from "./Shell.jsx";
import "./styles.css";

function Login(p) {
  return (
    <main class="login">
      <section class="page">
        <div class="page-header">
          <h1>Local Fabric</h1>
        </div>
        <div class="page-body">
          <output aria-live="polite">{notice()}</output>
          <Show when={p.replacement}>
            <label>
              New access token · copy before reconnecting
              <input
                readonly
                value={p.replacement}
                onFocus={(e) => e.currentTarget.select()}
              />
            </label>
            <button onClick={p.dismiss}>Dismiss</button>
          </Show>
          <form
            class="login-form"
            onSubmit={(e) => {
              e.preventDefault();
              setNotice("");
              p.dismiss();
              const form = e.currentTarget;
              login(
                form.secret.value.trim().replace(/^Bearer /, ""),
                form.remember.checked,
              );
            }}
          >
            <label>
              Access token (UART: <code>fabric token</code>)
              <input
                name="secret"
                type="password"
                required
                autocomplete="off"
              />
            </label>
            <label class="check">
              <input name="remember" type="checkbox" autocomplete="off" />{" "}
              Remember this browser
            </label>
            <button class="primary">Connect</button>
          </form>
        </div>
      </section>
    </main>
  );
}
function SettingsPage(p) {
  const [rotating, setRotating] = createSignal(false);
  async function rotate() {
    if (
      rotating() ||
      !confirm(
        "Replace this board’s access token? Every client will be disconnected.",
      )
    ) {
      return;
    }
    setRotating(true);
    const secret = token();
    try {
      const res = await fetch("/settings/token/rotate", {
        method: "POST",
        cache: "no-store",
        headers: { Authorization: "Bearer " + secret },
      });
      if (!res.ok) {
        throw Error(res.status + " " + (await res.text()));
      }
      p.onReplace(await res.text());
      clearToken(secret);
    } finally {
      setRotating(false);
    }
  }
  return (
    <section>
      <For each={p.features}>{(feature) => feature.Settings && <feature.Settings />}</For>
      <button
        disabled={link() !== "Live" || rotating()}
        onClick={() => attempt(rotate)}
      >
        Rotate access token
      </button>
    </section>
  );
}
function Commissioning() {
  const [message, setMessage] = createSignal("");
  async function submit(action, args) {
    try {
      await mcp.call(action, args);
      setMessage(
        action === "commission.start"
          ? "Pairing requested."
          : action === "matter.node.remove" ? "Removal requested." : "Cancellation requested.",
      );
    } catch (e) {
      setMessage(e.message);
    }
  }
  return (
    <section>
      <a class="back-link" href="#devices">
        ← Devices
      </a>
      <h1>Pair a device</h1>
      <form
        onSubmit={(e) => {
          e.preventDefault();
          const code = e.currentTarget.elements.code.value.trim();
          submit("commission.start", { code });
        }}
      >
        <label>
          Onboarding code
          <input name="code" placeholder="MT:… or manual code" required />
        </label>
        <button class="primary" disabled={status()?.membership === "pending"}>
          Commission
        </button>
        <button type="button" onClick={() => submit("commission.cancel", {})}>
          Cancel
        </button>
      </form>
      <output>{message()}</output>
      <p>Board membership: {status()?.membership ?? "—"}</p>
      <Show when={matterNodes().length}>
        <h2>Matter nodes</h2>
        <For each={matterNodes()}>{(node) => (
          <div class="device-tools">
            <span>{node.matter_node_id} · {node.device_ids.length} {node.device_ids.length === 1 ? "device" : "devices"}</span>
            <button class="danger" disabled={status()?.membership === "pending"} onClick={() => {
              if (confirm(`Remove Matter node ${node.matter_node_id} and all its devices?`)) {
                submit("matter.node.remove", { matter_node_id: node.matter_node_id });
              }
            }}>Remove node</button>
          </div>
        )}</For>
      </Show>
    </section>
  );
}
function Pages(p) {
  return (
    <>
      <Show when={p.page === "status"}>
        <StatusPage />
      </Show>
      <Show when={p.page === "settings"}>
        <SettingsPage features={p.features} onReplace={p.onReplace} />
      </Show>
      <Show when={p.page === "devices" && p.detail === "pair"}>
        <Commissioning />
      </Show>
      <div hidden={p.page !== "devices" || p.detail === "pair"}>
        <DevicePanel features={p.features}
          detail={p.page === "devices" && p.detail !== "pair" ? p.detail : null}
        />
      </div>
      <Show when={p.page === "activity"}>
        <DeviceActivity />
      </Show>
      <For each={p.features}>{(feature) => (
        <Show when={p.routes[feature.id]()}>
          <div hidden={p.page !== feature.id}>
            <feature.Page route={p.routes[feature.id]()} visible={p.page === feature.id} />
          </div>
        </Show>
      )}</For>
    </>
  );
}
function App(p) {
  const [replacement, setReplacement] = createSignal("");
  connect(p.features);
  return (
    <Show
      when={token()}
      fallback={
        <Login replacement={replacement()} dismiss={() => setReplacement("")} />
      }
    >
      <Shell features={p.features}>
        {(page, detail, routes) => (
          <Pages
            page={page()}
            detail={detail()}
            features={p.features}
            routes={routes}
            onReplace={setReplacement}
          />
        )}
      </Shell>
    </Show>
  );
}
async function start() {
  const response = await fetch("/ui/features", { cache: "no-store" });
  if (!response.ok) {
    throw Error("HTTP " + response.status);
  }
  const enabled = await response.json();
  const features = [];
  if (enabled.includes("automation")) {
    features.push((await import("./automation/automation.jsx")).default);
  }
  render(() => <App features={features} />, document.getElementById("app"));
}
start().catch((error) => {
  document.getElementById("app").textContent = "Could not load the Web UI: " + error.message;
});
