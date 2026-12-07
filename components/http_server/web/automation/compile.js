// The form is the only source of truth while editing. Derive the watch list and Lua together.
const list = (v) => (Array.isArray(v) ? v : [v]);
const quote = (s) =>
  '"' +
  s.replace(
    /[\x00-\x1f"\\]/g,
    (c) => "\\" + String(c.charCodeAt(0)).padStart(3, "0"),
  ) +
  '"';
const literal = (v) => (typeof v === "string" ? quote(v) : String(v));
const fail = (msg) => {
  throw Error(msg);
};
function sameSource(a, b) {
  if (a.weather || b.weather) {
    return a.weather === b.weather;
  }
  if (a.clock || b.clock) {
    return a.clock === b.clock;
  }
  return (
    a.device === b.device &&
    a.endpoint === b.endpoint &&
    a.cluster === b.cluster &&
    a.property === b.property
  );
}
function clockTest(c) {
  const tests = ["v"];
  if (c.weekdays) {
    if (
      !Array.isArray(c.weekdays) ||
      !c.weekdays.length ||
      c.weekdays.some((d) => !Number.isInteger(d) || d < 1 || d > 7) ||
      new Set(c.weekdays).size !== c.weekdays.length
    ) {
      fail("Invalid weekdays");
    }
    tests.push(
      "(" + c.weekdays.map((d) => "v.weekday == " + d).join(" or ") + ")",
    );
  }
  const minute = "v.hour*60+v.minute";
  if (c.at !== undefined) {
    if (
      !Number.isInteger(c.at) ||
      c.at < 0 ||
      c.at >= 1440 ||
      c.start !== undefined ||
      c.end !== undefined
    ) {
      fail("Invalid clock time");
    }
    tests.push(minute + " == " + c.at);
  } else if (c.start !== undefined || c.end !== undefined) {
    if (
      !Number.isInteger(c.start) ||
      !Number.isInteger(c.end) ||
      c.start < 0 ||
      c.start >= c.end ||
      c.end > 1440
    ) {
      fail("Invalid clock window");
    }
    tests.push(minute + " >= " + c.start, minute + " < " + c.end);
  }
  return tests.join(" and ");
}
const inEnum = (v, choices) =>
  !choices?.length || choices.some((x) => (x?.value ?? x) === v);
function validValue(v, s) {
  if (s.type !== "enum" && !inEnum(v, s.enum)) {
    return false;
  }
  switch (s.type) {
    case "boolean":
      return typeof v === "boolean";
    case "string":
      return typeof v === "string";
    case "enum":
      return (
        (typeof v === "string" || Number.isInteger(v)) &&
        (v === s.value || s.enum?.some((x) => (x?.value ?? x) === v))
      );
    case "integer":
    case "float":
    case "number":
      return (
        Number.isFinite(v) &&
        (s.type !== "integer" || Number.isInteger(v)) &&
        !(v < s.min || v > s.max) &&
        (!s.step || Math.abs(v / s.step - Math.round(v / s.step)) < 1e-7)
      );
    default:
      return false;
  }
}
function test(p, properties) {
  if (p.clock === "minute") {
    return clockTest(p);
  }
  const prop = properties.find((x) => sameSource(x, p))?.meta;
  if (!prop || p.type !== prop.type) {
    fail("Unknown or changed property: " + p.property);
  }
  if (p.type === "boolean" && ["true", "false"].includes(p.op)) {
    return "v == " + p.op;
  }
  if (
    p.type === "boolean" ||
    ![
      "==",
      "!=",
      ...(p.type === "number" ? ["<", "<=", ">", ">="] : []),
    ].includes(p.op) ||
    !validValue(p.value, prop)
  ) {
    fail("Invalid comparison for " + p.property);
  }
  return (
    "v ~= nil and v " + (p.op === "!=" ? "~=" : p.op) + " " + literal(p.value)
  );
}
function step(s, actions) {
  if (s.delay_s !== undefined) {
    if (!Number.isInteger(s.delay_s) || s.delay_s < 1 || s.delay_s > 86400) {
      fail("Delay must be 1–86400 seconds");
    }
    return "automation.delay(" + s.delay_s + ")";
  }
  const hook = typeof s.hook === "string";
  const a = actions.find((x) =>
    hook
      ? x.hook === s.hook
      : !x.hook &&
        x.device === s.device &&
        x.endpoint === s.endpoint &&
        x.cluster === s.cluster &&
        x.name === s.name,
  );
  if (!a) {
    fail("Unknown action: " + (s.hook ?? s.name));
  }
  const specs = Object.entries(a.meta.arguments ?? {}),
    args = s.arguments ?? {};
  if (
    specs.length !== Object.keys(args).length ||
    specs.some(
      ([k, spec]) =>
        !Object.hasOwn(args, k) ||
        !validValue(args[k], spec) ||
        (hook &&
          spec.type === "string" &&
          new TextEncoder().encode(args[k]).length > 512),
    )
  ) {
    fail("Invalid arguments for " + (s.hook ?? s.name));
  }
  const table =
    "{" +
    specs.map(([k]) => "[" + quote(k) + "]=" + literal(args[k])).join(",") +
    "}";
  return hook
    ? "automation.call(" + quote(s.hook) + "," + table + ")"
    : "matter.invoke_action(" +
        [s.device, s.endpoint, quote(s.cluster), quote(s.name), table].join(
          ",",
        ) +
        ")";
}
function source(p) {
  if (p.clock) {
    return { clock: p.clock };
  }
  if (p.weather) {
    return { weather: p.weather };
  }
  const { device, endpoint, cluster, property } = p;
  return { device, endpoint, cluster, property };
}
function compileVisual(rule, editor, properties, actions) {
  const { triggers, conditions = [], otherwise = [] } = editor;
  if (!Array.isArray(triggers) || !triggers.length || triggers.length > 4) {
    fail("Select 1–4 triggers");
  }
  if (conditions.length > 4 || otherwise.length > 8) {
    fail("Too many conditions or actions");
  }
  const watches = [],
    lines = ["local c,p=event.current,event.previous"],
    matches = [];
  for (const [i, t] of triggers.entries()) {
    if (t.clock !== "minute" && !properties.some((x) => sameSource(t, x))) {
      fail("Unknown trigger source");
    }
    let watch = watches.find((w) => sameSource(w, t));
    if (!watch) {
      watch = { ...source(t), name: "t" + (watches.length + 1) };
      watches.push(watch);
    }
    const before = "p." + watch.name,
      after = "c." + watch.name;
    // The engine supplies a previous value only for a real change within one baseline.
    let match = before + "~=nil";
    if (t.op !== "changes") {
      const fn = "test" + i;
      lines.push(
        "local function " + fn + "(v) return " + test(t, properties) + " end",
      );
      match +=
        " and not " + fn + "(" + before + ") and " + fn + "(" + after + ")";
    }
    matches.push("(" + match + ")");
  }
  lines.push("if not (" + matches.join(" or ") + ") then return end");
  rule.when = watches;
  rule.independent = true;
  const any = editor.conditionMode === "any";
  const unavailable = 'return automation.skip("Condition unavailable")';
  if (any) {
    lines.push("local pass,missing=false,false", "repeat");
  } else if (otherwise.length) {
    lines.push("local pass=true");
  }
  for (const p of conditions) {
    const w = watches.find((t) => sameSource(t, p));
    const read = w
      ? "c." + w.name
      : p.clock
        ? "automation.local_time()"
        : p.weather
          ? "automation.weather(" + quote(p.weather) + ")"
          : "matter.get_property(" +
            [p.device, p.endpoint, quote(p.cluster), quote(p.property)].join(
              ",",
            ) +
            ")";
    const predicate = test(p, properties);
    lines.push("local v=" + read);
    if (any) {
      lines.push(
        "if v==nil then missing=true elseif " +
          predicate +
          " then pass=true break end",
      );
      continue;
    }
    lines.push("if v==nil then " + unavailable + " end");
    if (otherwise.length) {
      lines.push("pass=pass and (" + predicate + ")");
    } else {
      lines.push(
        "if not (" +
          predicate +
          ") then return automation.skip(" +
          quote(
            p.weather ??
              (p.clock
                ? "Outside selected local schedule"
                : p.cluster + "." + p.property),
          ) +
          ",v) end",
      );
    }
  }
  if (any) {
    // A match breaks out before the missing-value check. Only all-known misses can run Otherwise.
    lines.push("if missing then " + unavailable + " end", "until true");
    if (!otherwise.length) {
      lines.push(
        'if not pass then return automation.skip("No condition matched") end',
      );
    }
  }
  const steps = list(editor.action);
  if (!editor.action || !steps.length || steps.length > 8) {
    fail("Select 1–8 actions");
  }
  if (otherwise.length) {
    lines.push("if pass then");
  }
  lines.push(...steps.map((s) => step(s, actions)));
  if (otherwise.length) {
    if (!conditions.length) {
      fail("Otherwise needs a condition");
    }
    lines.push("else", ...otherwise.map((s) => step(s, actions)), "end");
  }
  return lines.join("\n");
}
// Older saved visual steps used `native` for the registered hook name.
export function restoreSteps(steps) {
  if (Array.isArray(steps)) {
    return steps.map(restoreSteps);
  }
  if (!steps?.native) {
    return steps;
  }
  const { native, ...step } = steps;
  return { ...step, hook: native };
}
export function savedRule(draft, properties, actions) {
  const rule = { enabled: draft.enabled, title: draft.title };
  if (draft.mode === "raw") {
    rule.when = draft.when;
    rule.source = draft.source;
    if (draft.independent || [draft.when].flat().some((w) => w?.weather)) {
      rule.independent = true;
    }
  } else {
    const editor = { triggers: draft.triggers, action: draft.action };
    const mode = draft.conditionMode ?? "all";
    if (mode !== "all" && mode !== "any") {
      fail("Unknown condition mode");
    }
    if (draft.conditions?.length) {
      editor.conditions = draft.conditions;
    }
    if (draft.conditions?.length > 1 && mode === "any") {
      editor.conditionMode = mode;
    }
    if (draft.otherwise?.length) {
      editor.otherwise = draft.otherwise;
    }
    rule.source = compileVisual(rule, editor, properties, actions);
    rule.editor = editor;
  }
  if (new TextEncoder().encode(JSON.stringify(rule)).length > 3072) {
    fail("Rule exceeds 3072 bytes");
  }
  return rule;
}
