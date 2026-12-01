import { For, Show } from "solid-js";
import { Fields, parameters } from "../fields.jsx";
import { Selector, pathKey, describePath } from "./PropertyFields.jsx";

export function ActionSteps(p) {
  const replace = (i, v) =>
    p.change(p.steps.map((old, j) => (j === i ? v : old)));
  return (
    <fieldset class="actions">
      <legend>Then do</legend>
      <For keyed={false} each={p.steps}>
        {(step, i) => {
          const initiallyOpen = i > 0 && !pathKey(step());
          return (
            <details class="rule-row" name="rule-step" open={initiallyOpen}>
              <summary>
                <span class="step-number">{i + 1}</span>
                {describePath(step(), p.options) || "Choose an action"}
              </summary>
              <fieldset data-then-step="">
                <Selector
                  label="Action"
                  required
                  options={p.options}
                  value={pathKey(step())}
                  change={(key) =>
                    replace(
                      i,
                      key === "delay" ? { delay_s: 1 } : (p.select(key) ?? {}),
                    )
                  }
                />
                <Show when={step().delay_s !== undefined}>
                  {" "}
                  <label>
                    Delay (seconds)
                    <input
                      required
                      type="number"
                      min="1"
                      max="86400"
                      step="1"
                      value={step().delay_s}
                      onInput={(e) =>
                        replace(i, {
                          delay_s: e.currentTarget.valueAsNumber,
                        })
                      }
                    />
                  </label>
                </Show>
                <Show when={p.descriptor(step())}>
                  {(a) => (
                    <div
                      onInput={(e) =>
                        replace(i, {
                          ...step(),
                          arguments: parameters(
                            e.currentTarget.closest("fieldset"),
                            a().meta.arguments,
                          ),
                        })
                      }
                    >
                      <Show when={step().native}>
                        <p>{a().meta.description}</p>
                      </Show>
                      <Fields
                        schema={a().meta.arguments}
                        defaults={step().arguments}
                      />
                    </div>
                  )}
                </Show>
                <Show when={pathKey(step()) || p.steps.length > 1}>
                  <button
                    type="button"
                    onClick={() => p.change(p.steps.filter((_, j) => j !== i))}
                  >
                    Remove step
                  </button>
                </Show>
              </fieldset>
            </details>
          );
        }}
      </For>
      <Show when={pathKey(p.steps.at(-1))}>
        <button
          class="add-row"
          type="button"
          disabled={p.steps.length >= 8}
          onClick={() => p.change([...p.steps, {}])}
        >
          Add step
        </button>
      </Show>
    </fieldset>
  );
}
