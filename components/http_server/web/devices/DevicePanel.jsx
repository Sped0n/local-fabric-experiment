import { For, Show, createSignal } from "solid-js";
import { devices, deviceState } from "../connection.js";
import { DeviceDetail } from "./DeviceDetail.jsx";
import { deviceType } from "./types/index.js";
import { DeviceTile } from "./DeviceTile.jsx";

export function DevicePanel(p) {
  const [room, setRoom] = createSignal(null);
  const rooms = () => [...new Set(devices.map((d) => d.room || ""))].sort();
  const activeRoom = () => (rooms().includes(room()) ? room() : null);
  const selected = () => devices.find((d) => d.device_id === Number(p.detail));
  return (
    <section id="device-browser">
      <Show
        when={p.detail}
        fallback={
          <>
            <div class="view-header">
              <div>
                <h1>Devices</h1>
                <p>
                  {devices.length} devices ·{" "}
                  {
                    devices.filter((d) => deviceState[d.device_id]?.online)
                      .length
                  }{" "}
                  online
                </p>
              </div>
              <a class="primary-link" href="#devices/pair">
                + Pair device
              </a>
            </div>
            <Show when={rooms().length > 1}>
              <div class="rooms" role="group" aria-label="Filter by room">
                <button
                  aria-pressed={String(activeRoom() === null)}
                  onClick={() => setRoom(null)}
                >
                  All rooms
                </button>
                <For each={rooms()}>
                  {(r) => (
                    <button
                      aria-pressed={String(r === activeRoom())}
                      onClick={() => setRoom(r)}
                    >
                      {r || "Unassigned"}
                    </button>
                  )}
                </For>
              </div>
            </Show>
            <For
              each={rooms().filter(
                (r) => activeRoom() === null || r === activeRoom(),
              )}
              fallback={<p>No devices reported yet.</p>}
            >
              {(r) => (
                <section class="room-section">
                  <Show when={rooms().length > 1 || r}>
                    <h2>{r || "Unassigned"}</h2>
                  </Show>
                  <For each={["Controls", "Sensors"]}>
                    {(group) => {
                      const items = () =>
                        devices.filter(
                          (d) =>
                            (d.room || "") === r &&
                            (deviceType(d.type).group ?? "Controls") === group,
                        );
                      return (
                        <Show when={items().length}>
                          <div class="tile-section">
                            <h3>
                              {group}
                              <small>{items().length}</small>
                            </h3>
                            <div class="device-grid">
                              <For each={items()}>
                                {(d) => <DeviceTile device={d} />}
                              </For>
                            </div>
                          </div>
                        </Show>
                      );
                    }}
                  </For>
                </section>
              )}
            </For>
          </>
        }
      >
        <Show
          when={selected()}
          keyed
          fallback={
            <p>
              Device unavailable. <a href="#devices">View devices</a>
            </p>
          }
        >
          {(d) => <DeviceDetail device={d} features={p.features} />}
        </Show>
      </Show>
    </section>
  );
}
