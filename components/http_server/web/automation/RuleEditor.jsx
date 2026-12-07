import { createSignal, createMemo, For, Show } from "solid-js";
import { mcp } from "../connection.js";
import { rules, setRules, hooks } from "./state.js";
import { showToast } from "../Toast.jsx";
import { Glyph } from "../Glyph.jsx";
import { parameters } from "../fields.jsx";
import { describePath, pathKey, paths } from "./PropertyFields.jsx";
import { weatherFields } from "./weather.js";
import { WatchFields } from "./WatchFields.jsx";
import { ConditionFields } from "./ConditionFields.jsx";
import { restoreSteps, savedRule } from "./compile.js";
import { Traces } from "./Traces.jsx";
import { ActionSteps } from "./ActionSteps.jsx";

const propertyOptions = () => [
  ...paths("properties"),
  ...Object.entries(weatherFields).map(([weather, [label, unit]]) => ({
    weather,
    label,
    meta: { type: "number", unit, step: 0.1 },
  })),
];
const blankRule = () => ({
  mode: "visual",
  enabled: true,
  conditions: [],
  title: "",
});
export function RuleEditor(p) {
  const props = createMemo(propertyOptions);
  const target = () => p.route.split("/")[1] ?? "";
  const traces = () =>
    target() !== "new" && p.route.split("/")[2] === "traces";
  const editorKey = () =>
    target() === "new" ? p.route.split("/").slice(1).join("/") : target();
  return (
    <section id="rules" class="rules">
      <Show
        when={editorKey()}
        keyed
        fallback={
          <>
            <div class="view-header">
              <div>
                <h1>Automation</h1>
                <p>
                  {rules().length} {rules().length === 1 ? "rule" : "rules"} ·{" "}
                  {rules().filter((r) => r?.enabled).length} enabled
                </p>
              </div>
              <div class="view-actions">
                <a class="action-link" href="#automation/traces">
                  Traces
                </a>
                <Show
                  when={rules().length < 32}
                  fallback={<small>Rule limit reached</small>}
                >
                  <a class="primary-link" href="#automation/new">
                    + Create automation
                  </a>
                </Show>
              </div>
            </div>
            <ul class="rule-list">
              <For each={rules()} fallback={<li>No rules yet.</li>}>
                {(row) => (
                  <li>
                    <a href={"#automation/" + row.rule_id}>
                      <span class="rule-icon">
                        <Glyph name="rule" />
                      </span>
                      <span class="rule-list-name">
                        <strong>{row.title || "Untitled automation"}</strong>
                        <small>
                          {describePath([row.when].flat()[0], props())}
                          {Array.isArray(row.when) && row.when.length > 1
                            ? " + " + (row.when.length - 1) + " more"
                            : ""}
                        </small>
                      </span>
                      <span
                        class="rule-state"
                        data-enabled={String(row.enabled)}
                      >
                        {row.enabled ? "Enabled" : "Disabled"}
                      </span>
                      <Glyph name="right" />
                    </a>
                  </li>
                )}
              </For>
            </ul>
          </>
        }
      >
        {(key) => {
          const [id, device] = key.split("/");
          if (id === "traces") {
            return <Traces visible={p.visible} />;
          }
          const existing = () =>
            rules().find((row) => row?.rule_id === Number(id));
          return (
            <Show
              when={id === "new" || existing()}
              fallback={
                <p>
                  Rule unavailable. <a href="#automation">All automations</a>
                </p>
              }
            >
              <div hidden={traces()}>
                <Editor id={id} initialDevice={Number(device) || undefined} />
              </div>
              <Show when={traces()}>
                <Traces
                  visible={p.visible}
                  ruleId={Number(id)}
                  title={existing()?.title}
                />
              </Show>
            </Show>
          );
        }}
      </Show>
    </section>
  );
}
function Editor(p) {
  const existing = () => rules().find((row) => row?.rule_id === Number(p.id));
  const original = existing();
  const [draft, setDraft] = createSignal(
    !original
      ? blankRule()
      : {
          enabled: original.enabled,
          title: original.title,
          when: original.when,
          independent: original.independent,
          // Never reinterpret a saved rule from a different trigger model.
          ...(original.editor?.triggers
            ? {
                ...original.editor,
                action: restoreSteps(original.editor.action),
                otherwise: restoreSteps(original.editor.otherwise),
                mode: "visual",
              }
            : { mode: "raw", source: original.source }),
        },
  );
  const [busy, setBusy] = createSignal(false),
    [naming, setNaming] = createSignal(!original),
    [error, setError] = createSignal("");
  let baseline = original;
  async function edit(operation) {
    setError("");
    try {
      await operation();
    } catch (e) {
      setError(e.message);
    }
  }
  const props = createMemo(propertyOptions),
    actions = createMemo(() => [
      ...paths("actions"),
      ...hooks().map((a) => ({
        hook: a.name,
        label: a.name,
        meta: a,
      })),
    ]);
  async function commit(definition) {
    if (busy()) {
      return;
    }
    const route = location.hash;
    setBusy(true);
    try {
      const expected = baseline
        ? { rule_id: baseline.rule_id, revision: baseline.revision }
        : {};
      const saved = definition
        ? JSON.parse(
            await mcp.call(baseline ? "rule.update" : "rule.create", {
              ...expected,
              definition,
            }),
          )
        : await mcp.call("rule.remove", expected);
      if (definition) {
        baseline = saved;
      }
      const updated = await mcp.read("fabric://automation/rules");
      if (location.hash === route) {
        if (!definition) {
          location.hash = "automation";
        } else if (p.id === "new") {
          location.replace("#automation/" + saved.rule_id);
        }
      }

      setRules(updated);
      showToast(definition ? "Rule saved" : "Rule deleted");
    } finally {
      setBusy(false);
    }
  }
  const set = (k, v) => setDraft({ ...draft(), [k]: v });
  const selected = (items, k) => {
    const p = items.find((o) => pathKey(o) === k);
    if (!p) {
      return undefined;
    }
    const { label, meta, ...rest } = p;
    return rest;
  };
  const steps = () =>
    Array.isArray(draft().action)
      ? draft().action.length
        ? draft().action
        : [{}]
      : [draft().action ?? {}];
  const stepOptions = createMemo(() => [
    { delay_s: 1, label: "Delay" },
    ...actions(),
  ]);
  const descriptor = (v) => actions().find((a) => pathKey(a) === pathKey(v));
  async function save(form) {
    const def = { ...draft() };
    if (
      (def.mode === "raw" &&
        (!def.when || (Array.isArray(def.when) && !def.when.length))) ||
      (def.mode === "visual" && !def.triggers?.length) ||
      (def.mode === "visual" && !def.action)
    ) {
      throw Error("Select what to watch and an action");
    }
    if (def.mode === "visual") {
      const readSteps = (items, section) =>
        items.map((step, i) => {
          if (step.delay_s !== undefined) {
            return step;
          }
          const desc = descriptor(step);
          if (!desc) {
            throw Error("Select an available action for each step");
          }
          return {
            ...step,
            arguments: parameters(
              form.querySelectorAll("." + section + " [data-then-step]")[i],
              desc.meta.arguments,
            ),
          };
        });
      const items = readSteps(steps(), "then");
      def.otherwise = readSteps(def.otherwise ?? [], "otherwise");
      if (!items.length) {
        throw Error("Add an action or delay");
      }
      def.action = items.length === 1 ? items[0] : items;
      delete def.source;
    }
    await commit(savedRule(def, props(), actions()));
  }
  return (
    <div class="editor">
      <a class="back-link" href="#automation">
        <Glyph name="back" /> Automation
      </a>
      <form
        ref={(form) =>
          form.addEventListener(
            "invalid",
            (e) => {
              // Native validation cannot focus a field inside a closed rule step.
              if (
                e.target !==
                form.querySelector(
                  "input:invalid,select:invalid,textarea:invalid",
                )
              ) {
                return;
              }
              const row = e.target.closest("details");
              if (row) {
                row.open = true;
              }
            },
            true,
          )
        }
        onSubmit={(e) => {
          e.preventDefault();
          edit(() => save(e.currentTarget));
        }}
      >
        <div class="rule-identity">
          <div class="rule-heading">
            <h1>
              {original
                ? draft().title || "Untitled automation"
                : "Create automation"}
            </h1>
            <Show when={original && !naming()}>
              <button
                class="rename-rule"
                type="button"
                onClick={() => {
                  setNaming(true);
                  requestAnimationFrame(() =>
                    document.querySelector(".title-input input")?.focus(),
                  );
                }}
              >
                Rename
              </button>
            </Show>
          </div>
          <label class="enable-rule">
            Enabled
            <input
              type="checkbox"
              checked={draft().enabled}
              onChange={(e) => set("enabled", e.currentTarget.checked)}
            />
          </label>
          <Show when={naming()}>
            <label class="title-input">
              Title
              <input
                placeholder="e.g. Evening lights"
                required={!original}
                maxLength="64"
                value={draft().title || ""}
                onInput={(e) => set("title", e.currentTarget.value)}
              />
            </label>
          </Show>
        </div>
        <Show when={draft().mode === "raw"}>
          <WatchFields
            seedDevice={p.initialDevice}
            when={draft().when}
            options={props()}
            change={(v) => set("when", v)}
          />
          <label class="lua-body">
            Lua body
            <textarea
              required
              spellcheck={false}
              placeholder={
                Array.isArray(draft().when)
                  ? "-- event.current.<input name>, event.previous.<input name>"
                  : "if not event.current then return end"
              }
              value={draft().source ?? ""}
              onInput={(e) => set("source", e.currentTarget.value)}
            />
          </label>
        </Show>
        <Show when={draft().mode === "visual"}>
          <ConditionFields
            trigger
            seedDevice={p.initialDevice}
            options={props()}
            conditions={draft().triggers ?? []}
            change={(v) => set("triggers", v)}
          />
          <ConditionFields
            options={props()}
            conditions={draft().conditions ?? []}
            mode={draft().conditionMode ?? "all"}
            changeMode={(v) => set("conditionMode", v)}
            change={(v) => set("conditions", v)}
          />
          <ActionSteps
            label="Then"
            steps={steps()}
            options={stepOptions()}
            descriptor={descriptor}
            select={(key) => selected(actions(), key)}
            change={(v) => set("action", v)}
          />
          <ActionSteps
            label="Otherwise"
            steps={draft().otherwise ?? []}
            options={stepOptions()}
            descriptor={descriptor}
            select={(key) => selected(actions(), key)}
            change={(v) => set("otherwise", v)}
          />
        </Show>

        <output aria-live="polite">{error()}</output>
        <div class="editor-footer">
          <button class="primary" disabled={busy()}>
            Save rule
          </button>
        </div>
        <details class="advanced">
          <summary>More options</summary>
          <div class="advanced-body">
            {" "}
            <label>
              Mode
              <select
                value={draft().mode}
                onChange={(e) => {
                  const mode = e.currentTarget.value;
                  const d = draft();
                  if (
                    (d.triggers?.length ||
                      d.when ||
                      d.action ||
                      d.conditions?.length ||
                      d.source) &&
                    !confirm(
                      "Clear this draft and switch mode? The saved rule keeps running until you save a replacement.",
                    )
                  ) {
                    e.currentTarget.value = d.mode;
                    return;
                  }
                  setDraft({
                    mode,
                    title: d.title ?? "",
                    enabled: d.enabled,
                    ...(mode === "visual"
                      ? { conditions: [] }
                      : { source: "" }),
                  });
                }}
              >
                <option value="visual">Visual</option>
                <option value="raw">Raw Lua</option>
              </select>
            </label>
            <Show when={existing()}>
              <a class="action-link" href={"#automation/" + p.id + "/traces"}>
                Traces
              </a>
              <button
                type="button"
                class="danger"
                disabled={busy()}
                onClick={() => {
                  if (confirm("Delete this rule?")) {
                    edit(() => commit(null));
                  }
                }}
              >
                Delete rule
              </button>
            </Show>
            <Show when={existing()?.editor}>
              <details>
                <summary>View saved rule as Lua</summary>
                <pre>{existing().source}</pre>
              </details>
            </Show>
          </div>
        </details>
      </form>
    </div>
  );
}
