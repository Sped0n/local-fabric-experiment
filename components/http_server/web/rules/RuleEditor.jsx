import { onCleanup, createSignal, createMemo, For, Show } from "solid-js";
import {
  rules,
  setRules,
  localActions,
  mcp,
  attempt,
  setNotice,
} from "../connection.js";
import { Glyph } from "../Glyph.jsx";
import { parameters } from "../fields.jsx";
import {
  describeTest,
  Selector,
  TestPredicate,
  makeTest,
  pathKey,
  paths,
} from "./PropertyFields.jsx";
import { ClockFields, clockOption } from "./ClockFields.jsx";
import { WhenFields } from "./WhenFields.jsx";
import { savedRule } from "./compile.js";
import { Traces } from "./Traces.jsx";
import { ActionSteps } from "./ActionSteps.jsx";

const blankRule = () => ({
  mode: "visual",
  enabled: true,
  conditions: [],
  title: "",
});
export function RuleEditor(p) {
  const props = createMemo(() => paths("properties"));
  const target = () => p.route.split("/")[1] ?? "";
  const history = () =>
    target() !== "new" && p.route.split("/")[2] === "history";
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
                  {rules().filter(Boolean).length}{" "}
                  {rules().filter(Boolean).length === 1 ? "rule" : "rules"} ·{" "}
                  {rules().filter((r) => r?.enabled).length} enabled
                </p>
              </div>
              <div class="view-actions">
                <a class="action-link" href="#automation/history">
                  Run history
                </a>
                <Show
                  when={rules().includes(null)}
                  fallback={<small>Rule limit reached</small>}
                >
                  <a class="primary-link" href="#automation/new">
                    + Create automation
                  </a>
                </Show>
              </div>
            </div>
            <ul class="rule-list">
              <For
                each={rules().filter(Boolean)}
                fallback={<li>No rules yet. Create one to get started.</li>}
              >
                {(row) => (
                  <li>
                    <a href={"#automation/" + row.rule_id}>
                      <span class="rule-icon">
                        <Glyph name="rule" />
                      </span>
                      <span class="rule-list-name">
                        <strong>{row.title || "Untitled automation"}</strong>
                        <small>
                          {row.editor
                            ? describeTest(
                                [row.editor.when].flat()[0],
                                props(),
                                !Array.isArray(row.editor.when),
                              ) +
                              (Array.isArray(row.editor.when) &&
                              row.editor.when.length > 1
                                ? " + " + (row.editor.when.length - 1) + " more"
                                : "")
                            : "Raw Lua"}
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
          if (id === "history") return <Traces visible={p.visible} />;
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
              <div hidden={history()}>
                <Editor id={id} initialDevice={Number(device) || undefined} />
              </div>
              <Show when={history()}>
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
          ...(original.editor
            ? { ...original.editor, mode: "visual" }
            : { mode: "raw", when: original.when, source: original.source }),
        },
  );
  const [busy, setBusy] = createSignal(false),
    [naming, setNaming] = createSignal(!original);
  let closed = false,
    baseline = original;
  onCleanup(() => {
    closed = true;
  });
  const props = createMemo(() => paths("properties")),
    actions = createMemo(() => [
      ...paths("actions"),
      ...localActions().map((a) => ({
        native: a.name,
        label: a.name,
        meta: a,
      })),
    ]);
  async function commit(definition) {
    if (busy()) return;
    setBusy(true);
    try {
      const rows = await mcp.read("fabric://automation/rules");
      const index =
        p.id === "new"
          ? rows.indexOf(null)
          : rows.findIndex((row) => row?.rule_id === Number(p.id));
      if (index < 0)
        throw Error(
          p.id === "new"
            ? "All rule slots are in use."
            : "This rule no longer exists.",
        );
      if (
        original &&
        ["enabled", "title", "source", "editor", "when"].some(
          (k) =>
            JSON.stringify(rows[index]?.[k]) !== JSON.stringify(baseline?.[k]),
        )
      )
        throw Error("This rule changed on the board. Reopen it before saving.");
      if (closed) return;
      if (definition)
        await mcp.call("rule.save", { slot: index + 1, definition });
      else await mcp.call("rule.remove", { slot: index + 1 });
      const updated = await mcp.read("fabric://automation/rules");
      if (!closed && location.hash.startsWith("#automation/")) {
        if (!definition) location.hash = "automation";
        else if (p.id === "new")
          location.replace("#automation/" + updated[index].rule_id);
      }
      baseline = updated[index];
      setRules(updated);
      setNotice(definition ? "Rule saved on board" : "Rule deleted");
    } finally {
      setBusy(false);
    }
  }
  const set = (k, v) => setDraft({ ...draft(), [k]: v });
  const selected = (items, k) => {
    const p = items.find((o) => pathKey(o) === k);
    if (!p) return undefined;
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
      !def.when ||
      (Array.isArray(def.when) && !def.when.length) ||
      (def.mode === "visual" && !def.action)
    )
      throw Error("Select a trigger and action");
    if (def.mode === "visual") {
      const items = steps().map((step, i) => {
        if (step.delay_s !== undefined) return step;
        const desc = descriptor(step);
        if (!desc) throw Error("Select an available action for each step");
        return {
          ...step,
          arguments: parameters(
            form.querySelectorAll("[data-then-step]")[i],
            desc.meta.arguments,
          ),
        };
      });
      if (!items.length) throw Error("Add an action or delay");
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
              )
                return;
              const row = e.target.closest("details");
              if (row) row.open = true;
            },
            true,
          )
        }
        onSubmit={(e) => {
          e.preventDefault();
          attempt(() => save(e.currentTarget));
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
        <WhenFields
          initialDevice={p.initialDevice}
          visual={draft().mode === "visual"}
          when={draft().when}
          options={props()}
          select={(key) => selected(props(), key)}
          change={(v) => set("when", v)}
        />
        <Show when={draft().mode === "raw"}>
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
          <Show
            when={draft().conditions?.length}
            fallback={
              <button
                type="button"
                class="add-row add-guard"
                onClick={() => set("conditions", [{}])}
              >
                Add condition
              </button>
            }
          >
            <fieldset class="conditions">
              <legend>
                Only if <small>Optional</small>
              </legend>
              <For keyed={false} each={draft().conditions}>
                {(c, i) => {
                  const update = (v) =>
                    set(
                      "conditions",
                      draft().conditions.map((old, j) => (j === i ? v : old)),
                    );
                  const initiallyOpen = !pathKey(c());
                  return (
                    <details
                      class="rule-row"
                      name="rule-step"
                      open={initiallyOpen}
                    >
                      <summary>
                        {describeTest(c(), props()) || "Choose a condition"}
                      </summary>
                      <fieldset>
                        <Selector
                          required
                          label={i === 0 ? "If input" : "And condition"}
                          options={[clockOption, ...props()]}
                          value={pathKey(c())}
                          change={(k) =>
                            update(
                              k === "clock:minute"
                                ? { clock: "minute", start: 1080, end: 1320 }
                                : (makeTest(
                                    props().find((v) => pathKey(v) === k),
                                  ) ?? {}),
                            )
                          }
                        />
                        <Show
                          when={c().clock}
                          fallback={
                            <TestPredicate
                              options={props()}
                              test={c()}
                              change={update}
                            />
                          }
                        >
                          <ClockFields condition input={c()} change={update} />
                        </Show>
                        <button
                          type="button"
                          onClick={() =>
                            set(
                              "conditions",
                              draft().conditions.filter((_, j) => j !== i),
                            )
                          }
                        >
                          Remove condition
                        </button>
                      </fieldset>
                    </details>
                  );
                }}
              </For>
              <button
                class="add-row"
                type="button"
                disabled={(draft().conditions?.length ?? 0) >= 4}
                onClick={() =>
                  set("conditions", [...(draft().conditions ?? []), {}])
                }
              >
                Add condition
              </button>
            </fieldset>
          </Show>
        </Show>
        <Show when={draft().mode === "visual"}>
          <ActionSteps
            steps={steps()}
            options={stepOptions()}
            descriptor={descriptor}
            select={(key) => selected(actions(), key)}
            change={(v) => set("action", v)}
          />
        </Show>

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
                    (d.when || d.action || d.conditions?.length || d.source) &&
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
              <a class="action-link" href={"#automation/" + p.id + "/history"}>
                Run history
              </a>
              <button
                type="button"
                disabled={busy()}
                onClick={() => {
                  if (confirm("Delete this rule?")) attempt(() => commit(null));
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
        <Show when={existing()?.diagnostic}>
          <small>{existing().diagnostic}</small>
        </Show>
      </form>
    </div>
  );
}
