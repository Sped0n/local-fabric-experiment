import { display, field } from "./shared.js";

export const operation = "rvc_operational_state",
  runMode = "rvc_run_mode",
  cleanMode = "rvc_clean_mode";
const state = field(operation, "state");

export function vacuumControls(clusters, preferredMode) {
  const status = clusters[operation]?.properties?.state?.value;
  const actions = clusters[operation]?.actions;
  const mode = clusters[runMode]?.properties?.mode;
  const current = mode?.enum?.find((option) => option.value === mode.value);
  const idle = current?.tags?.includes("idle");
  const atDock = status === "docked" || status === "charging";
  const ready = (status === "stopped" || atDock) && idle;
  const tasks = (
    clusters[runMode]?.actions?.set_mode?.arguments?.mode?.enum ?? []
  ).filter((option) => !option.tags?.includes("idle"));
  const selected =
    tasks.find((option) => option.value === preferredMode) ??
    tasks.find((option) => option.tags?.includes("cleaning")) ??
    tasks[0];

  let primary = { label: "Run" };
  if (status === "running" || status === "seeking_charger") {
    primary = {
      label: "Pause",
      cluster: operation,
      action: actions?.pause && "pause",
    };
  } else if (status === "paused" || (atDock && current && !idle)) {
    primary = {
      label: "Resume",
      cluster: operation,
      action: actions?.resume && "resume",
    };
  } else if (ready && selected) {
    primary = {
      label: "Run",
      cluster: runMode,
      action: "set_mode",
      args: { mode: selected.value },
    };
  }
  const canGoHome =
    !!actions?.go_home &&
    (status === "running" ||
      status === "paused" ||
      (status === "stopped" && (idle || !clusters[runMode])));
  return { ready, tasks, selected, primary, canGoHome };
}

export default {
  controls: [], // VacuumControls owns the run, clean and operational-state clusters.
  summary: (c) => display(c, state),
  quick(c) {
    const { primary } = vacuumControls(c);
    // Starting a new task requires choosing it in the detail view.
    return primary.cluster === operation && primary.action
      ? { ...primary, args: {} }
      : null;
  },
};
