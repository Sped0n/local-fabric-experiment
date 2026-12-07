import { For, Show, createSignal } from "solid-js";
import { attempt, mcp } from "../connection.js";
import { weather } from "./state.js";

import { weatherFields } from "./weather.js";
export function WeatherSettings() {
  const [choices, setChoices] = createSignal([]),
    [busy, setBusy] = createSignal(false);
  async function lookup(url, parse) {
    setBusy(true);
    setChoices([]);
    try {
      const r = await fetch(url, {
        credentials: "omit",
        referrerPolicy: "no-referrer",
        signal: AbortSignal.timeout(10000),
      });
      if (!r.ok) {
        throw Error("Location lookup unavailable");
      }
      const rows = parse(await r.json());
      if (!rows.length) {
        throw Error("No matching city");
      }
      setChoices(rows);
    } finally {
      setBusy(false);
    }
  }
  return (
    <section>
      <h2>Outdoor weather</h2>
      <Show when={weather()?.location}>
        {(loc) => (
          <p>
            {loc().name}{" "}
            <button
              onClick={() =>
                attempt(() => mcp.call("weather.clear_location", {}))
              }
            >
              Clear location
            </button>
          </p>
        )}
      </Show>
      <form
        onSubmit={(e) => {
          e.preventDefault();
          const query = e.currentTarget.elements.city.value.trim();
          if (query) {
            attempt(() =>
              lookup(
                "https://geocoding-api.open-meteo.com/v1/search?count=5&name=" +
                  encodeURIComponent(query),
                (data) =>
                  (data.results ?? []).map((r) => ({
                    name: [r.name, r.admin1, r.country_code]
                      .filter(Boolean)
                      .join(", "),
                    latitude: r.latitude,
                    longitude: r.longitude,
                  })),
              ),
            );
          }
        }}
      >
        <label>
          City
          <input name="city" required />
        </label>
        <button disabled={busy()}>Search</button>
        <button
          type="button"
          disabled={busy()}
          onClick={() =>
            attempt(() =>
              lookup("https://get.geojs.io/v1/ip/geo.json", (r) =>
                r.city
                  ? [
                      {
                        name: [r.city, r.country_code].join(", "),
                        latitude: Number(r.latitude),
                        longitude: Number(r.longitude),
                      },
                    ]
                  : [],
              ),
            )
          }
        >
          Suggest from network
        </button>
      </form>
      <For each={choices()}>
        {(loc) => (
          <button
            onClick={() =>
              attempt(async () => {
                await mcp.call("weather.set_location", loc);
                setChoices([]);
              })
            }
          >
            Use {loc.name}
          </button>
        )}
      </For>
      <Show when={weather()?.location}>
        <dl class="info">
          <For each={Object.entries(weatherFields)}>
            {([key, [name, unit]]) => (
              <>
                <dt>{name}</dt>
                <dd>
                  {weather()?.[key]
                    ? `${weather()[key].value} ${unit} · ${new Date(weather()[key].observed * 1000).toLocaleString()}`
                    : "Unknown"}
                </dd>
              </>
            )}
          </For>
        </dl>
      </Show>
      <small>
        <a href="https://open-meteo.com/">Open-Meteo</a> ·{" "}
        <a href="https://atmosphere.copernicus.eu/">CAMS air quality</a>
      </small>
    </section>
  );
}
