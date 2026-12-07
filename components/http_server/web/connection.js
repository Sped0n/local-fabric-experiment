import { createSignal, createEffect, createStore, reconcile } from "solid-js";
import { createClient } from "./mcp.js";

let mcp;

const tokenKey = "local-fabric.token";
function savedToken() {
  try {
    return (
      sessionStorage.getItem(tokenKey) || localStorage.getItem(tokenKey) || ""
    );
  } catch {
    return ""; // Browser storage may be disabled.
  }
}

const [token, setToken] = createSignal(savedToken()),
  [link, setLink] = createSignal("Disconnected"),
  [notice, setNotice] = createSignal("");
const [devices, setDevices] = createStore([]),
  [deviceState, setDeviceState] = createStore({}),
  [matterNodes, setMatterNodes] = createSignal([]),
  [status, setStatus] = createSignal(null),
  [weather, setWeather] = createSignal(null),
  [deviceActivity, setDeviceActivity] = createSignal(null),
  [rules, setRules] = createSignal(null),
  [hooks, setHooks] = createSignal([]);

const resources = {
  "fabric://status": setStatus,
  "fabric://matter/nodes": setMatterNodes,
  "fabric://automation/weather": setWeather,
  "fabric://devices/metadata": ({ devices }) =>
    setDevices(
      reconcile(
        Object.entries(devices).map(([id, identity]) => ({
          ...identity,
          device_id: Number(id),
        })),
        "device_id",
      ),
    ),
  "fabric://devices/state": (s) => setDeviceState(reconcile(s.devices)),
  "fabric://devices/activity": setDeviceActivity,
  "fabric://automation/hooks": setHooks,
  "fabric://automation/rules": setRules,
};

function login(secret, remember) {
  if (!secret) {
    return;
  }
  try {
    (remember ? localStorage : sessionStorage).setItem(tokenKey, secret);
  } catch {
    setNotice(
      "Browser storage unavailable. The token will not survive a reload.",
    );
  }
  setToken(secret);
}

function clearToken(secret) {
  try {
    for (const storage of [sessionStorage, localStorage]) {
      // Another tab may already have saved the replacement token.
      if (storage.getItem(tokenKey) === secret) {
        storage.removeItem(tokenKey);
      }
    }
  } catch {
    // With storage disabled, only the in-memory token needs clearing.
  }
  setToken("");
}

async function refreshStatus() {
  const previous = status();
  const client = mcp;
  const snapshot = await client.read("fabric://status");
  if (token() && client === mcp && status() === previous) {
    setStatus(snapshot);
  }
}

async function attempt(fn) {
  try {
    await fn();
  } catch (e) {
    setNotice(e.message);
  }
}
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
function connect() {
  createEffect(token, (secret) => {
    if (!secret) {
      setDevices(reconcile([]));
      setDeviceState(reconcile({}));
      setStatus(null);
      setMatterNodes([]);
      setRules(null);
      setDeviceActivity(null);
      setWeather(null);
      setHooks([]);
      return;
    }
    const abort = new AbortController();
    const client = createClient(secret, "/ui/mcp");
    mcp = client;

    const signal = abort.signal;
    (async () => {
      while (!signal.aborted) {
        try {
          setLink("Connecting");
          for await (const { initial, uris } of client.watch(
            Object.keys(resources),
            signal,
          )) {
            if (initial) {
              setLink("Live");
            }
            for (const uri of uris) {
              if (!Object.hasOwn(resources, uri)) {
                continue;
              }
              const snapshot = await client.read(uri);
              if (signal.aborted) {
                return;
              }
              resources[uri](snapshot);
            }
          }
        } catch (e) {
          if (signal.aborted) {
            return;
          }
          if (e.message.startsWith("401 ")) {
            clearToken(secret);
            setNotice("Token rejected. Use the current serial token.");
            return;
          }
          setNotice(e.message);
        }
        setLink("Reconnecting");
        await wait(1000);
      }
    })();
    return () => abort.abort();
  });
}

export {
  mcp,
  token,
  login,
  clearToken,
  link,
  notice,
  setNotice,
  devices,
  matterNodes,
  deviceState,
  deviceActivity,
  rules,
  setRules,
  hooks,
  attempt,
  status,
  weather,
  refreshStatus,
  connect,
};
