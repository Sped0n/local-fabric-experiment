import { Show } from "solid-js";
import { deviceState, link } from "../connection.js";
import { Glyph } from "../Glyph.jsx";
import { deviceCommands } from "./commands.js";
import { deviceType, tileView } from "./types/index.js";

export function DeviceTile(p) {
  const d = p.device,
    state = () => deviceState[d.device_id],
    commands = deviceCommands(d.device_id);
  const view = () => tileView(deviceType(d.type), state()?.endpoints ?? {});
  const online = () => (link() === "Live" ? state()?.online : undefined);
  return (
    <article class="device-card">
      <div class="tile-line">
        <a class="device-link" href={"#devices/" + d.device_id}>
          <span class="tile-icon" data-kind={d.type}>
            <Glyph name={d.type} />
          </span>
          <span class="tile-name">
            <strong>{d.name}</strong>
            <small class="tile-meta">
              <span
                class="tile-status"
                data-online={online() == null ? undefined : String(online())}
              >
                {online() == null ? "Unknown" : online() ? "Online" : "Offline"}
              </span>
              <Show when={commands.error() || (online() && view().summary)}>
                {(detail) => <span role="status">{detail()}</span>}
              </Show>
            </small>
          </span>
        </a>
        <Show
          when={view().quick}
          fallback={
            <a
              class="tile-details"
              href={"#devices/" + d.device_id}
              aria-label={"Open " + d.name}
            >
              <Glyph name="right" />
            </a>
          }
        >
          {(q) => (
            <button
              class={q().pressed == null ? "tile-action" : "power"}
              type="button"
              disabled={commands.disabled()}
              aria-busy={commands.sending()}
              aria-label={d.name + " · " + q().label}
              aria-pressed={
                q().pressed == null ? undefined : String(q().pressed)
              }
              onClick={() =>
                commands.send(view().ep, q().cluster, q().action, q().args)
              }
            >
              {q().label}
            </button>
          )}
        </Show>
      </div>
    </article>
  );
}
