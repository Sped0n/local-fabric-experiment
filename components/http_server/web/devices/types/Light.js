import { field, power, display, powerButton, value } from "./shared.js";
const brightness = field("level_control", "level_percent", "set_level");
export default {
  controls: [
    power,
    brightness,
    {
      cluster: "color_control",
      property: "hue_degrees",
      companion: "saturation_percent",
      action: "set_color",
    },
    field("color_control", "color_temperature_kelvin", "set_color_temperature"),
  ],
  summary(c) {
    return [
      display(c, power),
      value(c, power)?.value !== false && display(c, brightness),
    ]
      .filter(Boolean)
      .join(" · ");
  },
  quick: powerButton,
};
