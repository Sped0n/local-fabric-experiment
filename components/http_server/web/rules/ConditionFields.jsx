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
    <fieldset class="conditions">
      <legend>Only if</legend>
      <For keyed={false} each={p.conditions}>
        {(condition, i) => {
          const update = (v) =>
            p.change(p.conditions.map((old, j) => (j === i ? v : old)));
          const initiallyOpen = !pathKey(condition());
          return (
            <RuleRow
              initiallyOpen={initiallyOpen}
              summary={
                describeTest(condition(), p.options) || "Choose a condition"
              }
              removeLabel="Remove condition"
              onRemove={() => p.change(p.conditions.filter((_, j) => j !== i))}
            >
              <fieldset>
                <Selector
                  required
                  label={i === 0 ? "Condition" : "And condition"}
                  options={[clockOption, ...p.options]}
                  value={pathKey(condition())}
                  change={(key) =>
                    update(
                      key === "clock:minute"
                        ? { clock: "minute", start: 1080, end: 1320 }
                        : (makeTest(
                            p.options.find((o) => pathKey(o) === key),
                          ) ?? {}),
                    )
                  }
                />
                <Show
                  when={condition().clock}
                  fallback={
                    <TestPredicate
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
        disabled={p.conditions.length >= 4}
        onAdd={() => p.change([...p.conditions, {}])}
      >
        Add condition
      </AddRow>
    </fieldset>
  );
}
