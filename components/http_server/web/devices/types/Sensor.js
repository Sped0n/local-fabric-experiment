import { field, display, value } from "./shared.js";
import { capabilityName } from "../capabilities.js";
const controls = [
  field("temperature_measurement", "temperature_celsius"),
  field("occupancy_sensing", "occupied"),
  field("boolean_state", "state"),
  field("relative_humidity_measurement", "humidity_percent"),
  field("illuminance_measurement", "illuminance_lux"),
  field("pressure_measurement", "pressure_hpa"),
  field("power_source", "battery_percent"),
];
export default {
  group: "Sensors",
  controls,
  summary(c) {
    const row = controls.find((r) => value(c, r));
    return row
      ? capabilityName(row.cluster, row.property) + " · " + display(c, row)
      : "";
  },
};
