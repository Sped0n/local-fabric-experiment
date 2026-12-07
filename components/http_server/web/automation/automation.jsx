import { Show } from "solid-js";
import { RuleEditor } from "./RuleEditor.jsx";
import { WeatherSettings } from "./WeatherSettings.jsx";
import { rules, setRules, weather, setWeather, setHooks } from "./state.js";
import "./automation.css";

export default {
  id: "automation",
  title: "Automation",
  resources: {
    "fabric://automation/weather": setWeather,
    "fabric://automation/hooks": setHooks,
    "fabric://automation/rules": setRules,
  },
  reset() {
    setRules(null);
    setWeather(null);
    setHooks([]);
  },
  Page: (p) => <Show when={rules()}><RuleEditor route={p.route} visible={p.visible} /></Show>,
  Settings: () => <Show when={weather()}><WeatherSettings /></Show>,
  DeviceAction: (p) => <Show when={rules()}>
    <a class="action-link" href={"#automation/new/" + p.deviceId}>Create automation</a>
  </Show>,
};
