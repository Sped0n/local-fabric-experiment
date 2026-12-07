import { For, Show, createMemo, createSignal, onCleanup } from "solid-js";
import { link, notice } from "./connection.js";
import { Toast } from "./Toast.jsx";

const basePages = {
  status: "System Status",
  settings: "System Settings",
  devices: "Devices",
  activity: "Activity",
};
const system = ["status", "settings"];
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
  const pages = { ...basePages };
  const matter = ["devices", "activity"];
  // Retain the last route so returning to a feature preserves an open editor.
  const routes = {};
  for (const feature of p.features) {
    pages[feature.id] = feature.title;
    matter.push(feature.id);
    routes[feature.id] = createMemo((previous) =>
      hash().split("/")[0] === feature.id ? hash() : previous,
    );
  }
  const section = () => hash().split("/")[0];
  const page = () => Object.hasOwn(pages, section()) ? section() : "devices";
  const detail = () => section() === page() ? hash().split("/")[1] : null;
  let drawer,
    main,
    gridScroll = 0;
  const navigate = () => {
    if (page() === "devices" && !hash().includes("/")) {
      gridScroll = main.scrollTop;
    }
    setHash(route());
    if (!system.includes(page())) {
      setMatterOpen(true);
    }
    if (drawer.open) {
      drawer.close();
    }
    requestAnimationFrame(() => {
      main.scrollTop =
        page() === "devices" && !hash().includes("/") ? gridScroll : 0;
    });
  };
  const desktop = matchMedia("(min-width: 1024px)");
  const closeOnDesktop = () => {
    if (desktop.matches && drawer.open) {
      drawer.close();
    }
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
          href={"#" + (page() !== id ? routes[id]?.() || id : id)}
          aria-current={page() === id ? "page" : undefined}
          title={pages[id]}
          onClick={() => {
            if (drawer.open) {
              drawer.close();
            }
          }}
        >
          {!nested && <Icon name={id} />}
          <span>{pages[id]}</span>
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
            } else {
              setMatterOpen(!matterOpen());
            }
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
            <For each={matter}>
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
          ) {
            drawer.close();
          }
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
              <Show when={page() !== "devices" && !Object.hasOwn(routes, page())}>
                <div class="page-header">
                  <h1>{pages[page()]}</h1>
                </div>
              </Show>
              <div class="page-body">
                {p.children(page, detail, routes)}
              </div>
            </section>
          </div>
        </main>
      </div>
      <Toast />
    </div>
  );
}
