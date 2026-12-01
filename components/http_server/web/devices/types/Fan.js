import { field, power, display, powerButton, value } from "./shared.js";
const mode = field("fan_control", "mode", "set_mode");
export default {
  controls: [power, mode, field("fan_control", "percent", "set_percent")],
  summary(c) {
    return value(c, power)?.value === false
      ? "Off"
      : display(c, mode) || display(c, power);
  },
  quick: powerButton,
};
