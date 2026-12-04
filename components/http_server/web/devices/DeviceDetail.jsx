import { For, Show, createSignal } from "solid-js";
import { matterNodes, deviceState, attempt, mcp, rules } from "../connection.js";
import { DeviceActivity } from "../DeviceActivity.jsx";
import { EndpointControls } from "./EndpointControls.jsx";
import { deviceCommands } from "./commands.js";
import { deviceType } from "./types/index.js";
export function DeviceDetail(p) {
  const d = p.device,
    node = () => matterNodes().find((n) => n.device_ids.includes(d.device_id)),
    state = () => deviceState[d.device_id],
    endpoints = () => state()?.endpoints ?? {};
  const commands = deviceCommands(d.device_id),
    [draft, setDraft] = createSignal(null);
  return (
    <article class="device-detail">
      <a class="back-link" href="#devices">
        ← Devices
      </a>
      <header class="view-header">
        <div>
          <h1>{d.name}</h1>
          <p>
            #{d.device_id} ·{" "}
            {!state() ? "Loading…" : state().online ? "Online" : "Offline"} ·{" "}
            {d.room || "Unassigned"}
          </p>
        </div>
        <Show when={rules()}>
          <a class="action-link" href={"#automation/new/" + d.device_id}>
            Create automation
          </a>
        </Show>
      </header>
      <div class="detail-columns">
        <section class="control-pane" aria-busy={commands.sending()}>
          <h2>Controls & readings</h2>
          <For
            each={Object.keys(endpoints())}
            fallback={<p>No endpoint data reported.</p>}
          >
            {(ep) => (
              <section class="endpoint-section">
                <Show when={Object.keys(endpoints()).length > 1}>
                  <h3>
                    {endpoints()[ep].name || "Endpoint"} · #{ep}
                  </h3>
                </Show>
                <EndpointControls
                  type={deviceType(d.type)}
                  endpoint={endpoints()[ep]}
                  ep={ep}
                  commands={commands}
                />
              </section>
            )}
          </For>
          <Show when={commands.error()}>
            <output role="alert">{commands.error()}</output>
          </Show>
        </section>
        <DeviceActivity deviceId={d.device_id} />
      </div>
      <details class="manage-device">
        <summary>Manage device</summary>
        <div class="device-tools">
          <Show
            when={draft()}
            fallback={
              <button
                type="button"
                onClick={() => setDraft({ name: d.name, room: d.room })}
              >
                Edit name &amp; room
              </button>
            }
          >
            {(initial) => {
              return (
                <form
                  onSubmit={(e) => {
                    e.preventDefault();
                    const { name, room } = e.currentTarget.elements;
                    const args = {
                      device_id: d.device_id,
                      name: name.value.trim(),
                      room: room.value.trim(),
                    };
                    attempt(async () => {
                      await mcp.call("device.set_identity", args);
                      setDraft(null);
                    });
                  }}
                >
                  <label>
                    Name
                    <input
                      name="name"
                      required
                      maxlength="63"
                      value={initial().name}
                    />
                  </label>
                  <label>
                    Room
                    <input name="room" maxlength="63" value={initial().room} />
                  </label>
                  <div class="view-actions">
                    <button>Save identity</button>
                    <button type="button" onClick={() => setDraft(null)}>
                      Cancel
                    </button>
                  </div>
                </form>
              );
            }}
          </Show>
          <button
            class="danger"
            disabled={!node()}
            onClick={() => {
              const owner = node();
              if (owner &&
                confirm(
                  `Remove Matter node ${owner.matter_node_id} and all its devices?`,
                )
              ) {
                attempt(() =>
                  mcp.call("matter.node.remove", { matter_node_id: owner.matter_node_id }),
                );
              }
            }}
          >
            Remove node
          </button>
        </div>
      </details>
    </article>
  );
}
