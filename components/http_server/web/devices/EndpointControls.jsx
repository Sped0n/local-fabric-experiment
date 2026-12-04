import { For, Show } from "solid-js";
import { Fields, parameters } from "../fields.jsx";
import { capabilityName, reading } from "./capabilities.js";
import { SetpointControl } from "./SetpointControl.jsx";
import { VacuumControls } from "./VacuumControls.jsx";
import { cleanMode, operation, runMode } from "./types/Vacuum.js";

function PropertyControl(p) {
  const row = p.row,
    key = p.property,
    arg = key === row.property ? (row.argument ?? key) : key;
  const prop = () => p.cluster.properties[key],
    schema = () => p.cluster.actions?.[row.action]?.arguments?.[arg];
  const name = () => capabilityName(row.cluster, key),
    value = () => prop().value;
  function send(v) {
    const args = { [arg]: v };
    if (row.companion) {
      const other = key === row.property ? row.companion : row.property;
      args[other] = p.cluster.properties[other].value;
    }
    p.commands.send(p.ep, row.cluster, row.action, args);
  }
  return (
    <div class="property-control">
      <div class="property-line">
        <span>{name()}</span>
        <Show
          when={p.writable && schema()?.type === "boolean"}
          fallback={
            <Show
              when={p.writable && schema()?.enum}
              fallback={
                <Show
                  when={p.writable && row.stepper}
                  fallback={
                    <strong>{reading(row.cluster, key, prop())}</strong>
                  }
                >
                  <SetpointControl
                    label={name()}
                    value={value()}
                    schema={schema()}
                    disabled={p.commands.disabled() || value() == null}
                    onCommit={send}
                  />
                </Show>
              }
            >
              <select
                aria-label={name()}
                disabled={p.commands.disabled()}
                value={String(value() ?? "")}
                onChange={(e) => {
                  const selected = schema().enum.find(
                    (v) => String(v?.value ?? v) === e.currentTarget.value,
                  );
                  e.currentTarget.value = String(value() ?? "");
                  if (selected != null) {
                    send(selected?.value ?? selected);
                  }
                }}
              >
                <Show
                  when={!schema().enum.some((v) => (v?.value ?? v) === value())}
                >
                  <option value={String(value() ?? "")}>
                    {reading(row.cluster, key, prop())}
                  </option>
                </Show>
                <For each={schema().enum}>
                  {(v) => (
                    <option
                      value={String(v?.value ?? v)}
                      selected={(v?.value ?? v) === value()}
                    >
                      {String(v?.label ?? v?.value ?? v)}
                    </option>
                  )}
                </For>
              </select>
            </Show>
          }
        >
          <button
            class="power"
            aria-label={name()}
            aria-pressed={value() == null ? "mixed" : String(value())}
            disabled={p.commands.disabled() || value() == null}
            onClick={() => send(!value())}
          >
            {reading(row.cluster, key, prop())}
          </button>
        </Show>
      </div>
      <Show
        when={
          p.writable &&
          !row.stepper &&
          !schema()?.enum &&
          schema()?.min != null &&
          schema()?.max != null
        }
      >
        <input
          class="level-slider"
          type="range"
          aria-label={name()}
          min={schema().min}
          max={schema().max}
          step={schema().step ?? 1}
          value={value() ?? schema().min}
          disabled={p.commands.disabled() || value() == null}
          onChange={(e) => {
            const v = e.currentTarget.valueAsNumber;
            e.currentTarget.value = value();
            send(v);
          }}
        />
      </Show>
    </div>
  );
}

// Render each advertised property and command once. Unmapped capabilities stay usable.
export function EndpointControls(p) {
  const clusters = () => p.endpoint.clusters ?? {};
  const vacuumCluster = (key) =>
    key === operation || key === cleanMode || key === runMode;
  const rows = () =>
    p.type.controls.filter(
      (r) => clusters()[r.cluster]?.properties?.[r.property],
    );
  function binds(r) {
    const c = clusters()[r.cluster],
      args = c?.actions?.[r.action]?.arguments;
    if (!args) {
      return false;
    }
    if (
      r.companion &&
      (c.properties[r.companion]?.value == null ||
        c.properties[r.property]?.value == null)
    ) {
      return false;
    }
    const keys = [
      r.argument ?? r.property,
      ...(r.companion ? [r.companion] : []),
    ];
    return (
      Object.keys(args).length === keys.length &&
      keys.every(
        (k) =>
          args[k] &&
          (args[k].type === "boolean" ||
            args[k].enum?.length ||
            (args[k].min != null && args[k].max != null)),
      )
    );
  }
  return (
    <div class="endpoint-controls">
      <Show when={Object.keys(clusters()).some(vacuumCluster)}>
        <VacuumControls clusters={clusters()} commands={p.commands} ep={p.ep} />
      </Show>
      <For each={rows()}>
        {(r) => (
          <>
            <PropertyControl
              row={r}
              property={r.property}
              cluster={clusters()[r.cluster]}
              writable={binds(r)}
              commands={p.commands}
              ep={p.ep}
            />
            <Show
              when={
                r.companion && clusters()[r.cluster].properties[r.companion]
              }
            >
              <PropertyControl
                row={r}
                property={r.companion}
                cluster={clusters()[r.cluster]}
                writable={binds(r)}
                commands={p.commands}
                ep={p.ep}
              />
            </Show>
          </>
        )}
      </For>
      <For each={Object.keys(clusters()).filter((key) => !vacuumCluster(key))}>
        {(c) => {
          const cluster = () => clusters()[c];
          return (
            <>
              <For
                each={Object.keys(cluster().properties ?? {}).filter(
                  (k) =>
                    !rows().some(
                      (r) =>
                        r.cluster === c &&
                        (r.property === k || r.companion === k),
                    ),
                )}
              >
                {(k) => (
                  <div class="property-line">
                    <span>{capabilityName(c, k)}</span>
                    <strong>{reading(c, k, cluster().properties[k])}</strong>
                  </div>
                )}
              </For>
              <For
                each={Object.keys(cluster().actions ?? {}).filter(
                  (a) =>
                    !rows().some(
                      (r) => r.cluster === c && r.action === a && binds(r),
                    ),
                )}
              >
                {(a) => (
                  <form
                    class="endpoint-action"
                    onSubmit={(e) => {
                      e.preventDefault();
                      p.commands.send(
                        p.ep,
                        c,
                        a,
                        parameters(
                          e.currentTarget,
                          cluster().actions[a].arguments,
                        ),
                      );
                    }}
                  >
                    <Fields schema={cluster().actions[a].arguments} />
                    <button disabled={p.commands.disabled()}>
                      {capabilityName(c, a)}
                    </button>
                  </form>
                )}
              </For>
            </>
          );
        }}
      </For>
    </div>
  );
}
