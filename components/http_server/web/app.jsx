import { render } from "@solidjs/web";
import { Show, createMemo, createSignal } from "solid-js";
import {
  attempt,
  clearToken,
  connect,
  link,
  login,
  mcp,
  notice,
  rules,
  setNotice,
  status,
  token,
} from "./connection.js";
import { DevicePanel } from "./devices/DevicePanel.jsx";
import { DeviceActivity } from "./DeviceActivity.jsx";
import { RuleEditor } from "./rules/RuleEditor.jsx";
import { StatusPage } from "./StatusPage.jsx";
import { Shell } from "./Shell.jsx";
import "./styles.css";

function Login(p) {
  return (
    <main class="login">
      <section class="page">
        <div class="page-header">
          <h1>Local Fabric</h1>
          <p>
            Connect with the access token from <code>fabric token</code> on the
            board’s UART.
          </p>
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
              Board access token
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
    )
      return;
    setRotating(true);
    const secret = token();
    try {
      const res = await fetch("/settings/token/rotate", {
        method: "POST",
        cache: "no-store",
        headers: { Authorization: "Bearer " + secret },
      });
      if (!res.ok) throw Error(res.status + " " + (await res.text()));
      p.onReplace(await res.text());
      clearToken(secret);
      setNotice("Token replaced. Copy the new token, then reconnect.");
    } finally {
      setRotating(false);
    }
  }
  return (
    <section>
      <h2>Access token</h2>
      <p>Rotating the token replaces it for every client of this board.</p>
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
          : "Cancellation requested.",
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
      <p>Enter the Matter onboarding code to add a device to this fabric.</p>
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
      <a href="#devices">View devices</a>
    </section>
  );
}
function Pages(p) {
  // Keep an opened editor mounted: visiting Activity must not discard an unsaved rule.
  const openedEditor = createMemo((open) => open || p.page === "automation");
  return (
    <>
      <Show when={p.page === "status"}>
        <StatusPage />
      </Show>
      <Show when={p.page === "settings"}>
        <SettingsPage onReplace={p.onReplace} />
      </Show>
      <Show when={p.page === "devices" && p.detail === "pair"}>
        <Commissioning />
      </Show>
      <div hidden={p.page !== "devices" || p.detail === "pair"}>
        <DevicePanel
          detail={p.page === "devices" && p.detail !== "pair" ? p.detail : null}
        />
      </div>
      <Show when={p.page === "activity"}>
        <DeviceActivity />
      </Show>
      <Show when={openedEditor() && rules()}>
        <div hidden={p.page !== "automation"}>
          <RuleEditor route={p.ruleRoute} visible={p.page === "automation"} />
        </div>
      </Show>
    </>
  );
}
function App() {
  const [replacement, setReplacement] = createSignal("");
  connect();
  return (
    <Show
      when={token()}
      fallback={
        <Login replacement={replacement()} dismiss={() => setReplacement("")} />
      }
    >
      <Shell>
        {(page, detail, ruleRoute) => (
          <Pages
            page={page()}
            detail={detail()}
            ruleRoute={ruleRoute()}
            onReplace={setReplacement}
          />
        )}
      </Shell>
    </Show>
  );
}
render(App, document.getElementById("app"));
