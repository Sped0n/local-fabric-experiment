// Presentation only. Paths and command arguments always use the board's stable keys.
const labels = {
  "on_off.on": "Power",
  "on_off.set": "Set power",
  "level_control.level_percent": "Brightness",
  "level_control.set_level": "Set brightness",
  "boolean_state.state": "Sensor state",
  "occupancy_sensing.occupied": "Occupancy",
  temperature_celsius: "Temperature",
  local_temperature_c: "Room temperature",
  heating_setpoint_c: "Heating target",
  cooling_setpoint_c: "Cooling target",
  hue_degrees: "Hue",
  saturation_percent: "Saturation",
  color_temperature_kelvin: "Color temperature",
  illuminance_lux: "Illuminance",
  humidity_percent: "Humidity",
  pressure_hpa: "Pressure",
  level_percent: "Brightness (%)",
  temperature_c: "Temperature (°C)",
  battery_percent: "Battery",
  "fan_control.mode": "Fan mode",
  "fan_control.percent": "Fan speed",
  "rvc_clean_mode.mode": "Cleaning mode",
  "rvc_run_mode.mode": "Run mode",
  "rvc_clean_mode.set_mode": "Set cleaning mode",
  "rvc_run_mode.set_mode": "Set run mode",
  "rvc_operational_state.state": "Vacuum state",
  "thermostat.system_mode": "System mode",
};
export function capabilityName(cluster, key) {
  return (
    labels[cluster + "." + key] ||
    labels[key] ||
    key.replaceAll("_", " ").replace(/^./, (c) => c.toUpperCase())
  );
}
export function reading(cluster, key, prop) {
  if (prop?.value == null) {
    return "Unknown";
  }
  if (prop.label != null) {
    return prop.label;
  }
  if (
    cluster === "rvc_operational_state" &&
    key === "state" &&
    typeof prop.value === "string"
  ) {
    return prop.value.replaceAll("_", " ");
  }
  if (cluster === "on_off") {
    return prop.value ? "On" : "Off";
  }
  if (cluster === "occupancy_sensing") {
    return prop.value ? "Occupied" : "Unoccupied";
  }
  const units = {
    percent: "%",
    celsius: " °C",
    lux: " lx",
    hectopascals: " hPa",
  };
  return (
    String(prop.value) +
    (units[prop.unit] ?? (prop.unit ? " " + prop.unit : ""))
  );
}
