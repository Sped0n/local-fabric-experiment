import { power, display, powerButton } from "./shared.js";
export default {
  controls: [power],
  summary: (c) => display(c, power),
  quick: powerButton,
};
