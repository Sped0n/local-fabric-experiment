import { reading } from "../capabilities.js";

// A row binds a reported property to its optional command, on the same endpoint.
export function field(cluster, property, action, argument = property) {
  return { cluster, property, action, argument };
}
export const power = field("on_off", "on", "set");
export function value(clusters, row) {
  return clusters[row.cluster]?.properties?.[row.property];
}
export function display(clusters, row) {
  const prop = value(clusters, row);
  return prop ? reading(row.cluster, row.property, prop) : "";
}
export function powerButton(clusters) {
  const on = value(clusters, power)?.value;
  if (typeof on !== "boolean" || !clusters.on_off.actions?.set) return null;
  return {
    label: on ? "On" : "Off",
    pressed: on,
    cluster: "on_off",
    action: "set",
    args: { on: !on },
  };
}
