import { For, Show } from "solid-js";
import {
  describeTest,
  Selector,
  TestPredicate,
  makeTest,
  pathKey,
} from "./PropertyFields.jsx";
import { ClockFields, clockOption } from "./ClockFields.jsx";
import { AddRow, RuleRow } from "./RuleRow.jsx";

export function ConditionFields(p) {
  return (
    <fieldset class={p.trigger ? "triggers" : "conditions"}>
      <legend>{p.trigger ? "Trigger" : "Conditions"}</legend>
      <Show when={!p.trigger && p.conditions.length > 1}>
        <select
          aria-label="Condition mode"
          value={p.mode}
          onChange={(e) => p.changeMode(e.currentTarget.value)}
        >
          <option value="all" selected={p.mode === "all"}>
            Match all (AND)
          </option>
          <option value="any" selected={p.mode === "any"}>
            Match any (OR)
          </option>
        </select>
      </Show>
      <For
        keyed={false}
        each={p.trigger && !p.conditions.length ? [{}] : p.conditions}
      >
        {(condition, i) => {
          const update = (v) =>
            p.change(
              p.conditions.length
                ? p.conditions.map((old, j) => (j === i ? v : old))
                : [v],
            );
          const initiallyOpen = !pathKey(condition());
          return (
            <RuleRow
              initiallyOpen={initiallyOpen}
              summary={
                describeTest(condition(), p.options) ||
                (p.trigger ? "Choose a trigger" : "Choose a condition")
              }
              removeLabel={p.trigger ? "Remove trigger" : "Remove condition"}
              onRemove={() => p.change(p.conditions.filter((_, j) => j !== i))}
            >
              <fieldset>
                <Selector
                  required
                  initialDevice={
                    i === 0 && p.trigger ? p.seedDevice : undefined
                  }
                  label={
                    p.trigger
                      ? i
                        ? "Or trigger"
                        : "Trigger"
                      : i
                        ? p.mode === "any"
                          ? "Or condition"
                          : "And condition"
                        : "Condition"
                  }
                  options={[clockOption, ...p.options]}
                  value={pathKey(condition())}
                  change={(key) =>
                    update(
                      key === "clock:minute"
                        ? p.trigger
                          ? { clock: "minute", at: 1080 }
                          : { clock: "minute", start: 1080, end: 1320 }
                        : (makeTest(
                            p.options.find((o) => pathKey(o) === key),
                            p.trigger ? "changes" : undefined,
                          ) ?? {}),
                    )
                  }
                />
                <Show
                  when={condition().clock}
                  fallback={
                    <TestPredicate
                      trigger={p.trigger}
                      options={p.options}
                      test={condition()}
                      change={update}
                    />
                  }
                >
                  <ClockFields input={condition()} change={update} />
                </Show>
              </fieldset>
            </RuleRow>
          );
        }}
      </For>
      <AddRow
        disabled={
          p.conditions.length >= 4 || (p.trigger && !p.conditions.length)
        }
        onAdd={() => p.change([...p.conditions, {}])}
      >
        {p.trigger ? "Add trigger" : "Add condition"}
      </AddRow>
    </fieldset>
  );
}
