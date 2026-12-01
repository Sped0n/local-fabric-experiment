import { field, display, value } from "./shared.js";
const state = field("rvc_operational_state", "state");
export default {
  controls: [
    state,
    field("rvc_run_mode", "mode", "set_mode"),
    field("rvc_clean_mode", "mode", "set_mode"),
  ],
  summary: (c) => display(c, state),
  quick(c) {
    const s = value(c, state)?.value;
    const a = s === "running" ? "pause" : s === "paused" ? "resume" : null;
    return a && c.rvc_operational_state?.actions?.[a]
      ? {
          label: a === "pause" ? "Pause" : "Resume",
          cluster: state.cluster,
          action: a,
          args: {},
        }
      : null;
  },
};
