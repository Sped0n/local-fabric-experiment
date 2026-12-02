import { createSignal, onCleanup, Show } from "solid-js";

const [message, setMessage] = createSignal("");
let timer;

function dismiss() {
  clearTimeout(timer);
  setMessage("");
}

export function showToast(text) {
  clearTimeout(timer);
  setMessage(text);
  timer = setTimeout(dismiss, 3200);
}

export function Toast() {
  onCleanup(dismiss);
  return (
    <div class="toast" role="status">
      <Show when={message()}>
        <button type="button" onClick={dismiss} title="Dismiss notification">
          {message()}
        </button>
      </Show>
    </div>
  );
}
