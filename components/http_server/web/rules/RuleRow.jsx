import { Show } from "solid-js";
import { Glyph } from "../Glyph.jsx";

export function AddRow(p) {
  return (
    <button
      class="add-row"
      type="button"
      disabled={p.disabled}
      onClick={(e) => {
        // Named details groups keep the open row when another open row is inserted.
        const open = e.currentTarget.form.querySelector(".rule-row[open]");
        if (open) {
          open.open = false;
        }
        p.onAdd();
      }}
    >
      {p.children}
    </button>
  );
}

export function RuleRow(p) {
  function remove(e) {
    const group = e.currentTarget.closest("fieldset");
    const summary =
      e.currentTarget.previousElementSibling.querySelector("summary");
    const index = [...group.querySelectorAll("summary")].indexOf(summary);
    p.onRemove();
    requestAnimationFrame(() => {
      const rows = group.querySelectorAll("summary");
      (
        rows[index] ??
        rows[index - 1] ??
        group.querySelector(".add-row")
      )?.focus();
    });
  }
  return (
    <div class="rule-entry">
      <details class="rule-row" name="rule-step" open={p.initiallyOpen}>
        <summary>
          <Show when={p.number}>
            <span class="step-number">{p.number}</span>
          </Show>
          <span class="rule-summary" title={p.summary}>
            {p.summary}
          </span>
        </summary>
        {p.children}
      </details>
      <Show when={p.removeLabel}>
        <button
          type="button"
          class="remove-row"
          aria-label={p.removeLabel}
          title={p.removeLabel}
          onClick={remove}
        >
          <Glyph name="trash" />
        </button>
      </Show>
    </div>
  );
}
