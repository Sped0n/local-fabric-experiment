import { createSignal } from "solid-js";
import { deviceState, link, mcp } from "../connection.js";

export function deviceCommands(id) {
  const [sending, setSending] = createSignal(false),
    [feedback, setFeedback] = createSignal(""),
    [error, setError] = createSignal("");
  async function send(ep, cluster, action, args) {
    if (sending()) return;
    setSending(true);
    setError("");
    setFeedback("Sending…");
    try {
      await mcp.call("device.action", {
        device_id: id,
        endpoint_id: Number(ep),
        cluster,
        action,
        arguments: args,
      });
      setFeedback("Sent · values reflect device reports");
    } catch (e) {
      setError(e.message);
      setFeedback("Command failed: " + e.message);
    } finally {
      setSending(false);
    }
  }
  return {
    send,
    feedback,
    error,
    sending,
    disabled: () => sending() || link() !== "Live" || !deviceState[id]?.online,
  };
}
