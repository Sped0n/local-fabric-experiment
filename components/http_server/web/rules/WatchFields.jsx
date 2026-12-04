import { For, Show } from "solid-js";
import { describePath, Selector, pathKey } from "./PropertyFields.jsx";
import { AddRow, RuleRow } from "./RuleRow.jsx";

export function WatchFields(p) {
  const inputs = () =>
    Array.isArray(p.when) ? p.when : p.when ? [p.when] : [];
  const available = () => [
    ...p.options,
    { clock: "minute", label: "Local clock · every minute" },
  ];
  function commit(rows) {
    if (!rows.length) {
      return p.change(undefined);
    }
    if (
      rows.length === 1 &&
      !rows[0].clock &&
      !rows[0].weather &&
      !Array.isArray(p.when)
    ) {
      const { name, ...property } = rows[0];
      return p.change(property);
    }
    const names = new Set(rows.map((r) => r.name).filter(Boolean));
    p.change(
      rows.map((r) => {
        if (!pathKey(r) || r.name !== undefined) {
          return r;
        }
        let n = 1,
          name = r.clock ? "clock" : "input1";
        while (names.has(name)) {
          name = "input" + ++n;
        }
        names.add(name);
        return { ...r, name };
      }),
    );
  }
  return (
    <fieldset class="watches">
      <legend>Watch</legend>
      <For keyed={false} each={inputs().length ? inputs() : [{}]}>
        {(entry, i) => {
          const update = (v) => {
            const rows = [...inputs()];
            rows[i] = v;
            commit(rows);
          };
          const initiallyOpen = !pathKey(entry());
          return (
            <RuleRow
              initiallyOpen={initiallyOpen}
              summary={
                entry().clock
                  ? "Local clock · every minute"
                  : describePath(entry(), p.options) || "Choose what to watch"
              }
              removeLabel={
                (inputs().length > 1 || pathKey(entry())) && "Remove watch"
              }
              onRemove={() => commit(inputs().filter((_, j) => j !== i))}
            >
              <fieldset>
                <Selector
                  required
                  label="Watched input"
                  options={available().filter(
                    (v) =>
                      !inputs().some(
                        (r, j) => j !== i && pathKey(r) === pathKey(v),
                      ),
                  )}
                  initialDevice={
                    !i && !pathKey(entry()) ? p.seedDevice : undefined
                  }
                  value={pathKey(entry())}
                  change={(k) => {
                    const pick = available().find((v) => pathKey(v) === k);
                    const v = pick?.clock
                      ? { clock: "minute" }
                      : pick?.weather
                        ? { weather: pick.weather }
                        : pick
                          ? {
                              device: pick.device,
                              endpoint: pick.endpoint,
                              cluster: pick.cluster,
                              property: pick.property,
                            }
                          : {};
                    if (entry().name) {
                      v.name = entry().name;
                    }
                    update(v);
                  }}
                />
                <Show when={Array.isArray(p.when) && pathKey(entry())}>
                  <label>
                    Name in Lua
                    <input
                      required
                      maxLength="23"
                      pattern="[A-Za-z_][A-Za-z0-9_]*"
                      value={entry().name}
                      onInput={(e) =>
                        update({ ...entry(), name: e.currentTarget.value })
                      }
                    />
                  </label>
                </Show>
              </fieldset>
            </RuleRow>
          );
        }}
      </For>
      <Show when={inputs().length && inputs().every((v) => pathKey(v))}>
        <AddRow
          disabled={inputs().length >= 4}
          onAdd={() => commit([...inputs(), {}])}
        >
          Add watch
        </AddRow>
      </Show>
    </fieldset>
  );
}
