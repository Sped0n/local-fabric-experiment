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
  const quick = () => online() && view().quick;
  return (
    <article class="device-card">
      <a class="device-link" href={"#devices/" + d.device_id}>
        <span class="tile-icon" data-kind={d.type}>
          <Glyph name={d.type} />
        </span>
        <span class="tile-name">
          <strong title={d.name}>{d.name}</strong>
          <small class="tile-meta">
            <span
              class="tile-status"
              data-online={online() == null ? undefined : String(online())}
            >
              {online() == null ? "Unknown" : online() ? "Online" : "Offline"}
            </span>
            <Show when={commands.error() || (online() && view().summary)}>
              {(detail) => (
                <span class="tile-reading" role="status" title={detail()}>
                  {detail()}
                </span>
              )}
            </Show>
          </small>
        </span>
        <Show when={!quick()}>
          <span class="tile-chevron">
            <Glyph name="right" />
          </span>
        </Show>
      </a>
      <Show when={quick()}>
        {(q) => (
          <button
            class={["tile-action", { power: q().pressed != null }]}
            type="button"
            disabled={commands.disabled()}
            aria-busy={commands.sending()}
            aria-label={d.name + " · " + q().label}
            title={q().label}
            aria-pressed={q().pressed == null ? undefined : String(q().pressed)}
            onClick={() =>
              commands.send(view().ep, q().cluster, q().action, q().args)
            }
          >
            <span>
              {q().pressed == null ? q().label : q().pressed ? "On" : "Off"}
            </span>
          </button>
        )}
      </Show>
    </article>
  );
}
