import { Show, createEffect, createSignal } from "solid-js";
import { link, status, refreshStatus } from "./connection.js";

function bytes(value) {
  return !Number.isFinite(value)
    ? "—"
    : value >= 1024 * 1024
      ? (value / 1048576).toFixed(1) + " MiB"
      : (value / 1024).toFixed(1) + " KiB";
}
function uptime(s) {
  return s == null
    ? "—"
    : [
        Math.floor(s / 86400) ? Math.floor(s / 86400) + "d" : "",
        (Math.floor(s / 3600) % 24) + "h",
        (Math.floor(s / 60) % 60) + "m",
        (s % 60) + "s",
      ]
        .filter(Boolean)
        .join(" ");
}
function Heap(p) {
  return (
    <div class="heap-stat">
      <div class="property-line">
        <strong>{p.name}</strong>
        <span>{bytes(p.free)} free</span>
      </div>
      <Show when={p.total > 0}>
        <meter
          aria-label={p.name + " free"}
          value={p.free}
          min="0"
          max={p.total}
        />
        <small>
          {bytes(p.total)} total
          {p.min != null ? " · " + bytes(p.min) + " minimum free" : ""}
        </small>
      </Show>
    </div>
  );
}
export function StatusPage() {
  const [error, setError] = createSignal("");
  createEffect(link, (live) => {
    if (live !== "Live") {
      return;
    }
    let busy = false,
      closed = false;
    async function sample() {
      if (document.hidden || busy) {
        return;
      }
      busy = true;
      try {
        await refreshStatus();
        if (!closed) {
          setError("");
        }
      } catch (e) {
        if (!closed) {
          setError(e.message);
        }
      } finally {
        busy = false;
      }
    }
    sample();
    const timer = setInterval(sample, 5000);
    document.addEventListener("visibilitychange", sample);
    return () => {
      closed = true;
      clearInterval(timer);
      document.removeEventListener("visibilitychange", sample);
    };
  });
  return (
    <div class="system-status">
      <section>
        <h2>Board overview</h2>
        <Show when={error()}>
          <output>{error()}</output>
        </Show>
        <dl class="info">
          <dt>Connection</dt>
          <dd>{link()}</dd>
          <dt>Uptime</dt>
          <dd>{uptime(status()?.uptime_s)}</dd>
          <dt>Processor</dt>
          <dd>
            {status()?.target?.toUpperCase() ?? "—"}
            {status()?.cores ? " · " + status().cores + " cores" : ""}
          </dd>
          <dt>Silicon revision</dt>
          <dd>
            {status()?.revision != null
              ? Math.floor(status().revision / 100) +
                "." +
                (status().revision % 100)
              : "—"}
          </dd>
          <dt>ESP-IDF</dt>
          <dd>{status()?.sdk ?? "—"}</dd>
          <dt>Firmware build ID</dt>
          <dd>{status()?.build_id ?? "—"}</dd>
        </dl>
      </section>
      <section>
        <h2>Memory</h2>
        <Heap
          name="Internal RAM"
          free={status()?.free_internal_bytes}
          total={status()?.total_internal_bytes}
          min={status()?.min_free_internal_bytes}
        />
        <Show when={status()?.total_psram_bytes > 0}>
          <Heap
            name="PSRAM"
            free={status().free_psram_bytes}
            total={status().total_psram_bytes}
          />
        </Show>
      </section>
    </div>
  );
}
