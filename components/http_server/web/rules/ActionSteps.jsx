import { For, Show } from "solid-js";
import { Fields, parameters } from "../fields.jsx";
import { Selector, pathKey, describePath } from "./PropertyFields.jsx";

import { AddRow, RuleRow } from "./RuleRow.jsx";

export function ActionSteps(p) {
  const replace = (i, v) =>
    p.change(p.steps.map((old, j) => (j === i ? v : old)));
  return (
    <fieldset class={"actions " + p.label.toLowerCase()}>
      <legend>{p.label}</legend>
      <For keyed={false} each={p.steps}>
        {(step, i) => {
          const initiallyOpen = i > 0 && !pathKey(step());
          return (
            <RuleRow
              initiallyOpen={initiallyOpen}
              number={i + 1}
              summary={describePath(step(), p.options) || "Choose an action"}
              removeLabel={
                (pathKey(step()) || p.steps.length > 1) && "Remove action"
              }
              onRemove={() => p.change(p.steps.filter((_, j) => j !== i))}
            >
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
              </fieldset>
            </RuleRow>
          );
        }}
      </For>
      <Show when={!p.steps.length || pathKey(p.steps.at(-1))}>
        <AddRow
          disabled={p.steps.length >= 8}
          onAdd={() => p.change([...p.steps, {}])}
        >
          Add action
        </AddRow>
      </Show>
    </fieldset>
  );
}
