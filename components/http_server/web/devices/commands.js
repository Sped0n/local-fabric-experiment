import { createSignal } from "solid-js";
import { deviceState, link, mcp } from "../connection.js";

export function deviceCommands(id) {
  const [sending, setSending] = createSignal(false),
    [error, setError] = createSignal("");
  async function send(ep, cluster, action, args) {
    if (sending()) {
      return;
    }
    setSending(true);
    setError("");
    try {
      await mcp.call("device.invoke", {
        device_id: id,
        endpoint_id: Number(ep),
        cluster,
        action,
        arguments: args,
      });
    } catch (e) {
      setError("Command failed: " + e.message);
    } finally {
      setSending(false);
    }
  }
  return {
    send,
    error,
    sending,
    disabled: () => sending() || link() !== "Live" || !deviceState[id]?.online,
  };
}
