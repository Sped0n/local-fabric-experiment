import { For, Show, createSignal } from "solid-js";
import { devices, deviceState } from "../connection.js";

import { capabilityName, reading } from "../devices/capabilities.js";
const pathKey = (p) =>
  p?.weather
    ? "weather:" + p.weather
    : p?.clock
      ? "clock:" + p.clock
      : p?.delay_s !== undefined
        ? "delay"
        : p?.hook
          ? "hook:" + p.hook
          : p?.device
            ? [p.device, p.endpoint, p.cluster, p.property ?? p.name].join("/")
            : "";
function paths(collection) {
  return devices.flatMap((d) =>
    Object.entries(deviceState[d.device_id]?.endpoints ?? {}).flatMap(
      ([ep, e]) =>
        Object.entries(e.clusters ?? {}).flatMap(([cluster, c]) =>
          Object.entries(c[collection] ?? {}).map(([name, meta]) => ({
            device: d.device_id,
            endpoint: +ep,
            cluster,
            [collection === "properties" ? "property" : "name"]: name,
            meta,
            label:
              capabilityName(cluster, name) +
              (Object.keys(deviceState[d.device_id]?.endpoints ?? {}).length > 1
                ? " · " + e.name + " (#" + ep + ")"
                : ""),
          })),
        ),
    ),
  );
}
function Selector(p) {
  const group = (o) =>
    o.device
      ? String(o.device)
      : o.weather
        ? "weather"
        : o.clock
          ? "clock"
          : o.delay_s !== undefined
            ? "delay"
            : "hook";
  const groups = () => [...new Set(p.options.map(group))];
  const [chosen, choose] = createSignal(
    p.initialDevice ? String(p.initialDevice) : "",
  );
  const current = () => p.options.find((o) => pathKey(o) === p.value);
  const active = () => (current() ? group(current()) : chosen());
  const options = () => p.options.filter((o) => group(o) === active());
  function changeGroup(key) {
    choose(key);
    const items = p.options.filter((o) => group(o) === key);
    p.change(items.length === 1 ? pathKey(items[0]) : "");
  }
  return (
    <>
      <label>
        Device or source
        <select
          required={p.required}
          value={active()}
          onChange={(e) => changeGroup(e.currentTarget.value)}
        >
          <option value="">Choose a device or source…</option>
          <For each={groups()}>
            {(key) => (
              <option value={key} selected={active() === key}>
                {devices.find((d) => d.device_id === Number(key))?.name ??
                  {
                    clock: "Local clock",
                    weather: "Outdoor weather",
                    delay: "Delay",
                    hook: "Hooks",
                  }[key] ??
                  key}
              </option>
            )}
          </For>
        </select>
      </label>
      <label hidden={!active() && !p.value}>
        {p.label}
        <select
          required={p.required}
          disabled={!active() && !p.value}
          value={p.value}
          onChange={(e) => p.change(e.currentTarget.value)}
        >
          <option value="">Choose…</option>
          <Show when={p.value && !current()}>
            <option value={p.value} selected>
              {p.value} (unavailable)
            </option>
          </Show>
          <For each={options()}>
            {(o) => (
              <option value={pathKey(o)} selected={pathKey(o) === p.value}>
                {o.label}
              </option>
            )}
          </For>
        </select>
      </label>
    </>
  );
}
function describePath(path, items) {
  if (!path) {
    return "";
  }
  if (path.weather) {
    return items.find((o) => o.weather === path.weather)?.label ?? path.weather;
  }
  if (path.clock) {
    const time = (m) =>
      String(Math.floor(m / 60)).padStart(2, "0") +
      ":" +
      String(m % 60).padStart(2, "0");
    if (path.at != null) {
      return "Local clock · " + time(path.at);
    }
    if (path.start != null && path.end != null) {
      return "Local clock · " + time(path.start) + "–" + time(path.end);
    }
    return "Local clock";
  }
  if (path.delay_s !== undefined) {
    return "Wait " + path.delay_s + " s";
  }
  if (path.hook) {
    return path.hook;
  }
  if (!path.device) {
    return "";
  }
  const name =
    devices.find((d) => d.device_id === path.device)?.name ?? "#" + path.device;
  if (path.cluster === "level_control" && path.arguments?.level_percent != null) {
    return (
      "Set " + name + " brightness to " + path.arguments.level_percent + "%"
    );
  }
  if (path.cluster === "on_off" && typeof path.arguments?.on === "boolean") {
    return "Turn " + (path.arguments.on ? "on " : "off ") + name;
  }
  return (
    name +
    " · " +
    (items.find((o) => pathKey(o) === pathKey(path))?.label ??
      capabilityName(path.cluster, path.property || path.name))
  );
}
function operatorLabel(op, cluster) {
  if (op === "true" || op === "false") {
    if (cluster === "on_off") {
      return op === "true" ? "is on" : "is off";
    }
    if (cluster === "occupancy_sensing") {
      return op === "true" ? "is occupied" : "is unoccupied";
    }
    return "is " + op;
  }
  return (
    {
      changes: "changes",
      ">": "is above",
      "<": "is below",
      ">=": "is at least",
      "<=": "is at most",
      "==": "is equal to",
      "!=": "is not equal to",
    }[op] ?? op
  );
}
function describeTest(test, items) {
  const title = describePath(test, items);
  if (!title || test?.clock || !test.op) {
    return title;
  }
  const comparison = title + " " + operatorLabel(test.op, test.cluster);
  if (test.op === "changes" || test.type === "boolean") {
    return comparison;
  }
  const meta = items.find((o) => pathKey(o) === pathKey(test))?.meta;
  const option = meta?.enum?.find((o) => (o?.value ?? o) === test.value);
  return (
    comparison +
    " " +
    reading(test.cluster, test.property, {
      value: test.value,
      unit: meta?.unit,
      label: option?.label,
    })
  );
}
const operators = {
  boolean: ["true", "false"],
  enum: ["==", "!="],
  string: ["==", "!="],
  number: [">", "<", ">=", "<=", "==", "!="],
};
function choices(meta) {
  const out = [...(meta.enum ?? [])];
  if (meta.value != null && !out.some((v) => (v?.value ?? v) === meta.value)) {
    out.push({ value: meta.value, label: meta.label ?? meta.value });
  }
  return out;
}
function makeTest(p, op) {
  if (!p) {
    return undefined;
  }
  const { label, meta, ...path } = p;
  const t = { ...path, type: meta.type, op: op ?? operators[meta.type][0] };
  if (t.type !== "boolean" && t.op !== "changes") {
    const first = choices(meta)[0];
    t.value =
      t.type === "enum"
        ? (first?.value ?? first)
        : t.type === "number"
          ? (meta.value ?? 0)
          : "";
  }
  return t;
}
function TestPredicate(p) {
  const selected = () => p.options.find((v) => pathKey(v) === pathKey(p.test)),
    meta = () => selected()?.meta;
  return (
    <>
      <Show when={meta()}>
        <label>
          Operator
          <select
            value={p.test.op}
            onChange={(e) =>
              p.change(makeTest(selected(), e.currentTarget.value))
            }
          >
            <For
              each={
                p.trigger
                  ? ["changes", ...operators[meta().type]]
                  : operators[meta().type]
              }
            >
              {(op) => (
                <option value={op} selected={p.test.op === op}>
                  {operatorLabel(op, p.test.cluster)}
                </option>
              )}
            </For>
          </select>
        </label>
        <Show when={meta().type !== "boolean" && p.test.op !== "changes"}>
          <label>
            Value {meta().unit}
            <Show
              when={meta().type === "enum"}
              fallback={
                <input
                  required
                  type={meta().type === "number" ? "number" : "text"}
                  step={meta().step}
                  min={meta().min}
                  max={meta().max}
                  value={p.test.value ?? ""}
                  onInput={(e) =>
                    p.change({
                      ...p.test,
                      value:
                        meta().type === "number"
                          ? e.currentTarget.value === ""
                            ? null
                            : e.currentTarget.valueAsNumber
                          : e.currentTarget.value,
                    })
                  }
                />
              }
            >
              <select
                required
                onChange={(e) =>
                  p.change({
                    ...p.test,
                    value: JSON.parse(e.currentTarget.value),
                  })
                }
              >
                <For each={choices(meta())}>
                  {(v) => (
                    <option
                      selected={(v?.value ?? v) === p.test.value}
                      value={JSON.stringify(v?.value ?? v)}
                    >
                      {v?.label ?? String(v)}
                    </option>
                  )}
                </For>
              </select>
            </Show>
          </label>
        </Show>
      </Show>
    </>
  );
}

export {
  describePath,
  describeTest,
  Selector,
  TestPredicate,
  makeTest,
  pathKey,
  paths,
};
