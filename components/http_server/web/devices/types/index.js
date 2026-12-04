import Light from "./Light.js";
import Fan from "./Fan.js";
import Vacuum from "./Vacuum.js";
import Thermostat from "./Thermostat.js";
import Sensor from "./Sensor.js";
import Switch from "./Switch.js";
import Generic from "./Generic.js";
const types = {
  light: Light,
  fan: Fan,
  rvc: Vacuum,
  thermostat: Thermostat,
  sensor: Sensor,
  switch: Switch,
  plug: Switch,
};
export function deviceType(name) {
  return Object.hasOwn(types, name) ? types[name] : Generic;
}
// Never map a tile command to an arbitrary endpoint of a multi-endpoint device.
export function tileView(type, endpoints) {
  const ids = Object.keys(endpoints);
  if (!ids.length) {
    return { summary: "" };
  }
  if (ids.length > 1) {
    const states = Object.values(endpoints).map(
      (e) => e.clusters?.on_off?.properties?.on?.value,
    );
    return {
      summary: states.every((v) => typeof v === "boolean")
        ? states.filter(Boolean).length + " of " + ids.length + " on"
        : ids.length + " endpoints",
    };
  }
  const ep = ids[0],
    clusters = endpoints[ep].clusters ?? {};
  return { summary: type.summary(clusters), quick: type.quick?.(clusters), ep };
}
