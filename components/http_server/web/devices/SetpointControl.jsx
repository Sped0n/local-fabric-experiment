import { createSignal } from "solid-js";

export function SetpointControl(p) {
  let input;
  const [draft, setDraft] = createSignal(undefined);
  const current = () => draft() ?? p.value;

  function submit(e) {
    e.preventDefault();
    if (p.disabled) {
      return;
    }
    const target = input.valueAsNumber;
    e.currentTarget.reset();
    if (target !== p.value) {
      p.onCommit(target);
    }
  }

  function nudge(up) {
    if (up) {
      input.stepUp();
    } else {
      input.stepDown();
    }
    input.form.requestSubmit();
  }

  return (
    <form
      class="setpoint-control"
      onSubmit={submit}
      onReset={() => setDraft(undefined)}
    >
      <button
        type="button"
        aria-label={"Lower " + p.label}
        disabled={p.disabled || !(current() > p.schema.min)}
        onClick={() => nudge(false)}
      >
        −
      </button>
      <input
        ref={input}
        type="number"
        inputmode="decimal"
        aria-label={p.label + " (°C)"}
        required
        min={p.schema.min}
        max={p.schema.max}
        step={p.schema.step ?? 1}
        disabled={p.disabled}
        defaultValue={p.value ?? ""}
        onInput={() => setDraft(input.valueAsNumber)}
        onKeyDown={(e) => {
          if (e.key === "Escape") {
            input.form.reset();
          }
        }}
      />
      <span>°C</span>
      <button
        type="button"
        aria-label={"Raise " + p.label}
        disabled={p.disabled || !(current() < p.schema.max)}
        onClick={() => nudge(true)}
      >
        +
      </button>
      <button type="submit" hidden={draft() === undefined} disabled={p.disabled}>
        Apply
      </button>
    </form>
  );
}
