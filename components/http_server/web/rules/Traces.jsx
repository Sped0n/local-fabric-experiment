import { createEffect, createSignal, For, Show } from "solid-js";
import { mcp } from "../connection.js";
import { historyTime } from "../history.js";

const uri = "fabric://automation/runs";
function Feed(p) {
  const [snapshot, setSnapshot] = createSignal(null),
    [error, setError] = createSignal("");
  createEffect(
    () => mcp,
    (client) => {
      const stop = new AbortController();
      (async () => {
        while (!stop.signal.aborted) {
          try {
            for await (const _ of client.watch([uri], stop.signal)) {
              const s = await client.read(uri);
              if (stop.signal.aborted) return;
              setSnapshot(s);
              setError("");
            }
          } catch (e) {
            if (stop.signal.aborted) return;
            setError(e.message);
          }
          if (!stop.signal.aborted)
            await new Promise((r) => setTimeout(r, 1000));
        }
      })();
      return () => stop.abort();
    },
  );
  const rows = () =>
    (snapshot()?.finished ?? []).filter(
      (r) => !p.ruleId || r.rule_id === p.ruleId,
    );
  return (
    <>
      <div class="flex items-end gap-3">
        <small>
          Up to {snapshot()?.capacity ?? "…"} finished runs · RAM only, since
          restart
        </small>
      </div>
      <Show when={error()}>
        <p role="status">{error()}</p>
      </Show>
      <ul class="history">
        <For
          each={rows()}
          fallback={
            <li>{snapshot() ? "No runs in this view." : "Loading traces…"}</li>
          }
        >
          {(r) => (
            <li class="border-b border-divider py-1">
              <strong>
                Run #{r.id} · {r.title || "Untitled automation"} · {r.outcome}
              </strong>{" "}
              · {r.elapsed_ms} ms · {historyTime(r.time)}
              <div>{r.trigger}</div>
              <Show when={r.reason}>
                <div>{r.reason}</div>
              </Show>
            </li>
          )}
        </For>
      </ul>
    </>
  );
}
export function Traces(p) {
  return (
    <section class="traces">
      <a
        class="back-link"
        href={p.ruleId ? "#automation/" + p.ruleId : "#automation"}
      >
        ← {p.ruleId ? p.title || "Automation" : "Automations"}
      </a>
      <div class="view-header">
        <div>
          <h1>Run history</h1>
          <p>
            {p.ruleId
              ? "Finished runs for " + (p.title || "this rule")
              : "Finished runs across all automations"}
          </p>
        </div>
      </div>
      <Show when={p.visible}>
        <Feed ruleId={p.ruleId} />
      </Show>
    </section>
  );
}
