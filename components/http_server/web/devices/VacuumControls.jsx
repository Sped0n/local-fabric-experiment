import { createMemo, createSignal, For, Show } from "solid-js";
import { reading } from "./capabilities.js";
import {
  cleanMode,
  operation,
  runMode,
  vacuumControls,
} from "./types/Vacuum.js";

export function VacuumControls(p) {
  const [task, setTask] = createSignal();
  const view = createMemo(() => vacuumControls(p.clusters, task()));
  const property = (cluster, key) => p.clusters[cluster]?.properties?.[key];
  const cleanChoices = () =>
    p.clusters[cleanMode]?.actions?.set_mode?.arguments?.mode?.enum;
  function sendPrimary() {
    const { cluster, action, args } = view().primary;
    if (action) {
      p.commands.send(p.ep, cluster, action, args ?? {});
    }
  }
  return (
    <>
      <div class="property-line">
        <span>Vacuum state</span>
        <strong>
          {reading(operation, "state", property(operation, "state"))}
        </strong>
      </div>
      <Show when={property(runMode, "mode")}>
        <div class="property-line">
          <Show
            when={view().ready && view().selected}
            fallback={
              <>
                <span>Run mode</span>
                <strong>
                  {reading(runMode, "mode", property(runMode, "mode"))}
                </strong>
              </>
            }
          >
            <span>Task</span>
            <select
              aria-label="Task"
              disabled={p.commands.disabled()}
              value={String(view().selected.value)}
              onChange={(e) => setTask(Number(e.currentTarget.value))}
            >
              <For each={view().tasks}>
                {(option) => (
                  <option
                    value={option.value}
                    selected={option.value === view().selected.value}
                  >
                    {option.label}
                  </option>
                )}
              </For>
            </select>
          </Show>
        </div>
      </Show>
      <Show when={property(cleanMode, "mode")}>
        <div class="property-line">
          <span>Cleaning mode</span>
          <Show
            when={
              view().ready &&
              view().selected?.tags?.includes("cleaning") &&
              cleanChoices()?.length
            }
            fallback={
              <strong>
                {reading(cleanMode, "mode", property(cleanMode, "mode"))}
              </strong>
            }
          >
            <select
              aria-label="Cleaning mode"
              disabled={p.commands.disabled()}
              value={String(property(cleanMode, "mode").value ?? "")}
              onChange={(e) => {
                const target = Number(e.currentTarget.value);
                e.currentTarget.value = String(
                  property(cleanMode, "mode").value ?? "",
                );
                p.commands.send(p.ep, cleanMode, "set_mode", { mode: target });
              }}
            >
              <Show
                when={
                  !cleanChoices().some(
                    (o) => o.value === property(cleanMode, "mode").value,
                  )
                }
              >
                <option value={String(property(cleanMode, "mode").value ?? "")}>
                  {reading(cleanMode, "mode", property(cleanMode, "mode"))}
                </option>
              </Show>
              <For each={cleanChoices()}>
                {(option) => (
                  <option
                    value={option.value}
                    selected={
                      option.value === property(cleanMode, "mode").value
                    }
                  >
                    {option.label}
                  </option>
                )}
              </For>
            </select>
          </Show>
        </div>
      </Show>
      <div class="view-actions">
        <button
          class="primary"
          disabled={p.commands.disabled() || !view().primary.action}
          onClick={sendPrimary}
        >
          {view().primary.label}
        </button>
        <button
          disabled={p.commands.disabled() || !view().canGoHome}
          onClick={() => p.commands.send(p.ep, operation, "go_home", {})}
        >
          Go home
        </button>
      </div>
    </>
  );
}
