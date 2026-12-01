import { field, display } from "./shared.js";
const temperature = field("thermostat", "local_temperature_c");
const mode = field("thermostat", "system_mode", "set_mode", "mode");
const setpoint = (kind) => ({
  ...field(
    "thermostat",
    kind + "_setpoint_c",
    "set_" + kind + "_setpoint",
    "temperature_c",
  ),
  stepper: true,
});
export default {
  controls: [temperature, mode, setpoint("heating"), setpoint("cooling")],
  summary: (c) =>
    [display(c, temperature), display(c, mode)].filter(Boolean).join(" · "),
};
