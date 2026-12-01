import { For, Show, createMemo, createSignal, onCleanup } from "solid-js";
import { link, notice, rules } from "./connection.js";

const pages = {
  status: ["System Status", "Live board health, hardware and firmware."],
  settings: ["System Settings", "Manage access to this board."],
  devices: [
    "Devices",
    "Control devices by room. Open a device for activity and settings.",
  ],
  activity: [
    "Activity",
    "Recent property changes reported by devices on this fabric.",
  ],
  automation: [
    "Automation",
    "Edit rules and inspect their finished evaluation traces.",
  ],
};
const system = ["status", "settings"];
const matter = ["devices", "activity", "automation"];
const icons = {
  status: "M3 4h18v13H3z M8 21h8 M12 17v4",
  settings:
    "M3 6h5m5 0h8M3 12h10m5 0h3M3 18h3m5 0h10 M8 4v4h5V4z M13 10v4h5v-4z M6 16v4h5v-4z",
  matter: "M12 6v5M5 17v-6h14v6 M10 2h4v4h-4z M3 17h4v4H3z M17 17h4v4h-4z",
  menu: "M3 6h18 M3 12h18 M3 18h18",
  collapse: "m14 6-6 6 6 6",
  expand: "m10 6 6 6-6 6",
  down: "m6 9 6 6 6-6",
};
function Icon(p) {
  return (
    <svg
      aria-hidden="true"
      viewBox="0 0 24 24"
      fill="none"
      stroke="currentColor"
      stroke-width="1.6"
      stroke-linecap="round"
      stroke-linejoin="round"
    >
      <path d={icons[p.name]} />
    </svg>
  );
}

export function Shell(p) {
  const route = () => location.hash.slice(1);
  const [hash, setHash] = createSignal(route());
  const [collapsed, setCollapsed] = createSignal(false);
  const [matterOpen, setMatterOpen] = createSignal(true);
  const automation = () => rules() != null;
  const section = () => hash().split("/")[0];
  const page = () =>
    Object.hasOwn(pages, section()) &&
    (section() !== "automation" || automation())
      ? section()
      : "devices";
  let drawer,
    main,
    gridScroll = 0;
  const ruleRoute = createMemo((previous) =>
    section() === "automation" ? hash() : previous || "automation",
  );
  const navigate = () => {
    if (page() === "devices" && !hash().includes("/"))
      gridScroll = main.scrollTop;
    setHash(route());
    if (!system.includes(page())) setMatterOpen(true);
    if (drawer.open) drawer.close();
    requestAnimationFrame(() => {
      main.scrollTop =
        page() === "devices" && !hash().includes("/") ? gridScroll : 0;
    });
  };
  const desktop = matchMedia("(min-width: 1024px)");
  const closeOnDesktop = () => {
    if (desktop.matches && drawer.open) drawer.close();
  };
  window.addEventListener("hashchange", navigate);
  desktop.addEventListener("change", closeOnDesktop);
  onCleanup(() => {
    window.removeEventListener("hashchange", navigate);
    desktop.removeEventListener("change", closeOnDesktop);
  });
  function Navigation(n) {
    const compact = () => !n.mobile && collapsed();
    function navLink(id, nested) {
      return (
        <a
          href={
            "#" +
            (id === "automation" && page() !== "automation" ? ruleRoute() : id)
          }
          aria-current={page() === id ? "page" : undefined}
          title={pages[id][0]}
          onClick={() => {
            if (drawer.open) drawer.close();
          }}
        >
          {!nested && <Icon name={id} />}
          <span>{pages[id][0]}</span>
        </a>
      );
    }
    return (
      <nav aria-label="Main navigation">
        <For each={system}>{(id) => navLink(id, false)}</For>
        <button
          class={!system.includes(page()) ? "group-current" : ""}
          title="Matter"
          aria-expanded={!compact() && matterOpen()}
          onClick={() => {
            if (compact()) {
              setCollapsed(false);
              setMatterOpen(true);
            } else setMatterOpen(!matterOpen());
          }}
        >
          <Icon name="matter" />
          <span>Matter</span>
          <span class="chevron">
            <Icon name={matterOpen() ? "down" : "expand"} />
          </span>
        </button>
        <Show when={!compact() && matterOpen()}>
          <div class="subnav">
            <For
              each={matter.filter((id) => id !== "automation" || automation())}
            >
              {(id) => navLink(id, true)}
            </For>
          </div>
        </Show>
      </nav>
    );
  }
  return (
    <div class="shell">
      <aside class={"sidebar" + (collapsed() ? " compact" : "")}>
        <Navigation />
        <button
          class="rail-toggle"
          aria-label={collapsed() ? "Expand sidebar" : "Collapse sidebar"}
          onClick={() => setCollapsed(!collapsed())}
        >
          <Icon name={collapsed() ? "expand" : "collapse"} />
          <span>Collapse</span>
        </button>
      </aside>
      <dialog
        ref={drawer}
        class="drawer"
        aria-label="Navigation"
        onClick={(e) => {
          if (
            e.target === drawer &&
            e.clientX >= drawer.getBoundingClientRect().right
          )
            drawer.close();
        }}
      >
        <button class="close-menu" onClick={() => drawer.close()}>
          Close menu
        </button>
        <Navigation mobile />
      </dialog>
      <div class="workspace">
        <header class="statusbar">
          <button
            class="open-menu"
            aria-label="Open menu"
            onClick={() => drawer.showModal()}
          >
            <Icon name="menu" />
          </button>
          <strong>Local Fabric</strong>
          <span class="connection" data-live={String(link() === "Live")}>
            {link()}
          </span>
          <small class="board">ESP32-S31</small>
        </header>
        <main ref={main}>
          <div class="content-wrap">
            <output aria-live="polite">{notice()}</output>
            <section class="page" data-page={page()}>
              <Show when={page() !== "devices" && page() !== "automation"}>
                <div class="page-header">
                  <h1>{pages[page()][0]}</h1>
                  <p>{pages[page()][1]}</p>
                </div>
              </Show>
              <div class="page-body">
                {p.children(page, () => hash().split("/")[1], ruleRoute)}
              </div>
            </section>
          </div>
        </main>
      </div>
    </div>
  );
}
