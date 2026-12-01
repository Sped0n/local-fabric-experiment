import { For, Show } from "solid-js";
import { deviceActivity, devices } from "./connection.js";
import { historyTime } from "./history.js";
import { capabilityName, reading } from "./devices/capabilities.js";

export function DeviceActivity(p) {
  return (
    <section id={p.deviceId ? undefined : "activity-feed"}>
      <h2>{p.deviceId ? "Recent activity" : "Since restart"}</h2>
      <ol class="history">
        <For
          each={(deviceActivity() ?? []).filter(
            (row) => !p.deviceId || row.device === p.deviceId,
          )}
          fallback={
            <li>
              {deviceActivity() ? "No device transitions yet." : "Loading…"}
            </li>
          }
        >
          {(row) => {
            const device = () =>
              devices.find((d) => d.device_id === row.device);
            const fallbackName = "Device #" + row.device;
            const property = capabilityName(row.cluster, row.property);
            return (
              <li title={row.cluster + "." + row.property}>
                <div class="history-event">
                  <span>
                    <Show when={!p.deviceId}>
                      <Show when={device()} fallback={fallbackName + " (removed)"}>
                        {(d) => (
                          <a href={"#devices/" + row.device}>
                            {d().name || fallbackName}
                          </a>
                        )}
                      </Show>
                      {" · "}
                    </Show>
                    {property}
                  </span>
                  <strong>
                    {reading(row.cluster, row.property, {
                      value: row.current,
                      unit: row.unit,
                    })}
                    {row.truncated ? "…" : ""}
                  </strong>
                </div>
                <small>
                  #{row.device}/{row.endpoint} · {historyTime(row.time)}
                </small>
              </li>
            );
          }}
        </For>
      </ol>
    </section>
  );
}
