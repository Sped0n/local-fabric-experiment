# Local Fabric

Local Matter controller prototype for ESP32-S31. `examples/demo` runs the controller, HTTP server, SolidJS UI, and UART console on the board. `components/local_fabric` owns commissioning, stable logical device IDs, committed Matter reports, and optional Lua automation. See the [supported cluster contracts](components/local_fabric/manager/data_model/SCHEMA.md).

## Run on the board

Use ESP-IDF 6.2 and a multicast-capable lab LAN. The component manifest pins `sped0n/esp_matter` to `1.7.0-rc0.2`; the controller uses CHIP minimal mDNS, on-network commissioning, and test credentials. Put `CONFIG_DEMO_SSID` and `CONFIG_DEMO_PASSWORD` in the untracked `examples/demo/sdkconfig.local`.

```sh
cd examples/demo
idf.py -DIDF_TARGET=esp32s31 -DSDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.local' build
idf.py -p /dev/ttyUSB0 flash monitor
```

The demo uses hardware ECDSA signing (`CONFIG_MBEDTLS_HARDWARE_ECDSA_SIGN=y`). On ESP32-S31 rev 0.0, if the watchdog shows the Matter task stuck in `ecdsa_hal_gen_signature_inner` during pairing, disable hardware signing in `menuconfig` and rebuild. Hardware signature verification is a separate option.

Open the IP address printed on UART. At `fabric>`, run `fabric token` and paste the token into the web UI. By default, the token survives reloads in the current tab. Select **Remember this browser** to keep it across tabs and browser restarts at the same board URL. The board generates a random access token on first boot and stores it in NVS. **System Settings → Rotate access token** replaces it and disconnects every MCP client, including open subscription streams. Copy the replacement before dismissing it; UART can recover the current credential. Avoid sharing console logs containing tokens. Plain HTTP exposes bearer tokens on the wire: use only on a trusted isolated LAN or terminate TLS before exposing it elsewhere. This is a single-operator credential, not OAuth or per-user authorization.

The UI opens on **Matter → Devices**. Tiles show a summary and at most one quick action. For several endpoints, open the device to choose a target. Open a device for its recent reports, settings, all endpoint controls, or to start an automation with that device selected. **Pair device** opens Commissioning; its result is board-wide, not proof of which device was added. Activity shows the fabric-wide feed. Automation lists named rules when supported; open one to edit its trigger, conditions, ordered steps, or see its finished traces. **System Status** samples uptime, chip and firmware information, internal RAM, and PSRAM every five seconds while visible and connected. The online device count belongs to Devices.

Device presentations live in `components/http_server/web/devices/types/`. To add a type, define its summary, optional quick action and ordered detail controls in a module and register it in `types/index.js`. Detail controls bind only to the endpoint’s reported properties and supported commands. Unmapped properties and actions use the schema-based controls.

The firmware embeds the prebuilt files in `components/http_server/artifacts/`; `idf.py build` does not need Node. The shell contains System and Matter. `CONFIG_FABRIC_AUTOMATION` additionally embeds the automation JS and CSS. At startup the browser reads `/ui/features` and loads automation only if its service is available. Its rule editor, weather settings and resource subscriptions live together in `web/automation/` and use the shell’s MCP connection.

After a frontend change, run `pnpm install --frozen-lockfile && pnpm run build` in `components/http_server/web`, commit the rebuilt artifacts with their sources, and rebuild the firmware. One frontend build produces assets for both configurations.

A Matter factory reset does not erase Local Fabric’s NVS namespaces: `lf_core` (controller identity and node list), `lf_dmgr` (device IDs, names, rooms), or `automation` on the `rules` partition. There is no public Local Fabric factory-reset operation.

## C API

Use [fabric.h](components/local_fabric/include/fabric.h) to initialize one fabric handle. The `fabric_matter_*` group commissions and removes Matter nodes; `fabric_device_*` operates on stable logical device IDs. [fabric_automation.h](components/local_fabric/include/fabric_automation.h) adds optional rules, registered hooks, weather, and traces. Deinitialize automation before the fabric. An accepted request delivers one completion callback if supplied; immediate rejection delivers none. Use `fabric_json_free()` for owned JSON text and `cJSON_Delete()` for a property descriptor.

## HTTP and MCP

The local [2026-07-28](https://modelcontextprotocol.io/specification/2026-07-28) implementation is in `components/http_server/mcp/`: HTTP validation and dispatch, a fixed tool/resource catalog, and bounded subscription delivery. Both the web UI and the UART console are clients. There is no initialization handshake, protocol session, or 2025 compatibility adapter. Credential rotation is a separate authenticated Settings operation, never an MCP tool.

- Send one JSON-RPC request per `POST /mcp`. Include the bearer token, `Content-Type: application/json`, and `Accept: application/json, text/event-stream`. Supply the protocol version, client info and capabilities in `params._meta`; mirror the version and method in `MCP-Protocol-Version` and `Mcp-Method`. Mirror the tool name or resource URI in `Mcp-Name` for calls and reads. The [web client](components/http_server/web/mcp.js) has the request builder. Bodies are limited to 6144 bytes and 24 levels of nesting.
- The agent catalog exposes `device.get`, `device.invoke`, and (with automation enabled) `rule.create`, `rule.update`, and `rule.remove`. Discover device IDs in `fabric://devices/metadata`, then use `device.get` for one device’s state, endpoints and advertised actions. Other resources are `fabric://matter/nodes`, `fabric://devices/activity`, and, with automation, `fabric://automation/weather` and `fabric://automation/{rules,hooks,traces}`. Individual trace IDs can also be read directly.
- The Web UI and serial console use `POST /ui/mcp`. This adds `fabric://devices/state`, `fabric://status`, identity editing, node removal, commissioning and weather settings. Listing, calls, reads and subscriptions respect the endpoint catalog. Both endpoints accept the same token: catalog selection is not a separate permission level.
- `device.invoke` returning `accepted` means the action was submitted, not that the device reached the requested state. Read `device.get` or the exact property to observe reports.
- `resources/templates/list` advertises `fabric://devices/{device}/endpoints/{endpoint}/clusters/{cluster}/properties/{property}`. Read this URI for the property descriptor, or subscribe to receive updates only when that descriptor changes. Each stream can accept up to eight distinct exact properties plus the aggregate URIs. Inspect the acknowledgment for the accepted subset. These interests live only in RAM and never consume automation slots.
- For realtime updates, POST `subscriptions/listen` with `notifications.resourceSubscriptions`. The SSE response first acknowledges the accepted URIs. Read those resources for the initial snapshot, then reread each URI on `notifications/resources/updated`. Each message carries the listen request ID. Close the response to unsubscribe; reconnect with a fresh POST and snapshot. If a client also posts `notifications/cancelled`, the server acknowledges it with an empty `202 Accepted` but does not use the request ID to close any stream. Updates may coalesce. At most six watches run concurrently; ordinary tool calls and reads use no watch slots.

The UART console adds request metadata for you. Paste compact JSON without spaces at its prompt:

```text
fabric resources/list
fabric resources/read {"uri":"fabric://status"}
fabric tools/call {"name":"commission.start","arguments":{"code":"CODE-FROM-FIXTURE"}}
fabric resources/read {"uri":"fabric://devices/metadata"}
fabric tools/call {"name":"device.set_identity","arguments":{"device_id":7,"name":"Desk lamp","room":"Office"}}
fabric tools/call {"name":"device.invoke","arguments":{"device_id":1,"endpoint_id":1,"cluster":"on_off","action":"set","arguments":{"on":true}}}
```

Use IDs and capabilities actually reported by the board. `accepted` means admitted, not completed: inspect `fabric://status` for the terminal operation result and `fabric://devices/state` for what was observed. Renaming or moving a device invalidates only metadata after persistence; an unchanged save sends nothing. Live reports do not wake metadata subscribers. Adding or removing a device invalidates both resources. A room is a label (empty clears it), never part of the addressing scheme. Read `fabric://matter/nodes` for membership, including nodes with no discovered devices. Each row maps a compact hexadecimal `matter_node_id` string (such as `"0x29"`) to its numeric `device_ids`. `matter.node.remove` takes that node ID and removes the whole node, including siblings; failed unpairing retains local membership. Core membership, CHIP credentials, and Manager identity are separate durable stores, not a power-loss-atomic transaction.

## Rules

With `CONFIG_FABRIC_AUTOMATION=y`, 32 slots share a dedicated 256 KiB rules partition. Every writer saves the same definition: `enabled`, optional `title`, watched inputs (`when`), and Lua `source`. The visual editor generates the watches and source together and includes its editable form in an optional `editor` object. The board stores that object without interpreting it. Switching editor mode clears the draft; saving a raw replacement omits the editor data. A save checks watched properties and compiles (does not execute) Lua before replacing the stored rule. The editor validates visual operands and action arguments against the catalog; at execution the board validates invoked actions and hook arguments. All fields together must fit 3072 UTF-8 bytes.

Example raw definition (replace IDs with actual commissioned devices):

```json
{"enabled":true,"when":{"device":10,"endpoint":4,"cluster":"temperature_measurement","property":"temperature_celsius"},"source":"if event.previous <= 28 and event.current > 28 then matter.invoke_action(6, 8, 'fan_control', 'set_percent', {percent=55}) end"}
```

The evaluation worker runs Lua on known changes to watched values, without replay or persistent Lua globals. On success it hands ordered steps to a separate action worker. Only unfinished sequences need action records (at most one per rule). A delay pauses that sequence until a monotonic deadline; the action worker waits for the earliest deadline, new work or a device reply. A slow submission can hold up other actions but not evaluation. Editing or deleting a rule cancels unstarted steps; a command already being submitted cannot be recalled, and the slot stays busy until its reply has drained. New, missing and reconnected devices establish fresh baselines. If sampling or copying an input runs out of memory, that evaluation is skipped; the next good sample still compares against the last good value. Rules restore without requiring devices to be online. Existing rule definitions are restored without conversion of their Lua. Versioned writes use a new per-rule NVS key; older firmware does not read subsequent edits or deletions. Export definitions before downgrading. Device credentials are unchanged.

On an ESP32-S31 with 31 matching four-input rules, six contact-open bursts ran 186 sequences per firmware. Median contact report → lamp-on report was **469 ms with one worker, 304 ms with two**; contact report → last rule starting evaluation was **231 ms → 250 ms**. Terminal traces and both reported lamp transitions were verified. The action worker uses a 4 KiB stack (about 2.3 KiB headroom observed on this fixture, not a guarantee for custom hooks).

Bulk Local Fabric allocations (model arrays, report and activity snapshots, storage buffers, rules, traces and action runs) prefer PSRAM and fall back to ordinary internal RAM, not its low-priority reserve. Task stacks and synchronization keep their FreeRTOS allocations. The Lua VM remains PSRAM-only; the application owns the cJSON allocator hooks.

On the same 13-device S31, a placement probe verified all 31 concurrent run records (**6,944 B**) and the device snapshot arrays (**4,136 B** of payload) in PSRAM. In five batches of 31 five-second delays, the median drop in free internal RAM while waiting was **6,578 B before → 190 B after**. Each batch compares a median of seven active samples to the mean of its two adjacent idle medians; these are whole-board readings, not peak heap. The uninstrumented PSRAM build again completed all 186 complex sequences with a **304 ms** median report-to-lamp latency. The preceding same-session run was noisy (861–3,351 ms); these measurements support a placement improvement, not a claim of faster device response.

**Trigger → Conditions → Then → Otherwise.** Choose up to four trigger events. Any matching event starts one evaluation. “Rises above 28 °C” matches a crossing, not every poll above 28 °C. Clock triggers match entry into a selected local minute or time window. With two or more conditions, choose **Match all (AND)** (default) or **Match any (OR)**. AND runs Then only if every condition passes. OR runs Then on the first match, even if another reading is unavailable. Otherwise is optional: it runs only for a known non-match, never because a reading is missing. Without conditions, a matching trigger runs Then. Existing raw rules may still watch a contact and the local minute together:

```json
[{"name":"open","device":7,"endpoint":2,"cluster":"boolean_state","property":"state"},
 {"name":"clock","clock":"minute"}]
```

```lua
local function ready(s)
  return s.open and s.clock.weekday == 5 and s.clock.hour >= 18 and s.clock.hour < 22
end
if not ready(event.previous) and ready(event.current) then
  matter.invoke_action(3, 1, "on_off", "set", { on = true })
end
```

The engine captures watched properties together under the Manager lock. New visual rules use named `when` inputs with `independent: true`: each input establishes its own baseline. `event.current` contains known values, and `event.previous` contains only changed inputs with a valid baseline. No action on first observation, reconnect, or missed clock minutes. An unavailable input does not block unrelated trigger edges. Saved rules without this flag keep the original all-input baseline and complete previous snapshot.

Existing visual definitions without a `triggers` list open as raw Lua without reinterpretation.

**System Settings → Outdoor weather.** Search for a city, or explicitly ask the browser to suggest one by network location (GeoJS). Confirm the city to store its coordinates on the board. The board fetches Open-Meteo temperature (°C), humidity (%) and US AQI immediately after a location change and every ten minutes thereafter. The UI and rules read only the cache (`fabric://automation/weather`); no read performs network I/O. A failed request keeps the last observation and timestamp. Automation treats observations two hours old as unknown; a new city or recovery after staleness starts a new baseline. Use `{ "name":"outdoor", "weather":"temperature_c" }` in an independent watch, or `automation.weather("temperature_c")` to read a condition without watching it. Other keys are `humidity_percent` and `us_aqi`.

For a time **condition only**, do not watch the clock. Read it in the handler before invoking the action:

```lua
local t = automation.local_time()
if not t or t.weekday ~= 5 or t.hour < 18 or t.hour >= 22 then return end
```

This permits Friday 18:00–22:00 (end exclusive). Weekdays are Monday = 1 through Sunday = 7; hour is 0–23 and minute is 0–59. Each call reads the current local time. It is `nil` until the first successful SNTP sync since startup; after sync, the system clock keeps running through network outages. The demo uses `CONFIG_DEMO_TIMEZONE` (POSIX TZ, default `UTC0`) and `CONFIG_DEMO_NTP_SERVER` (default `pool.ntp.org`; set a reachable LAN server on isolated networks). Calling `local_time()` does not register a wake input.

`event.previous` and `event.current` are the trigger values. `matter.get_property()` reads the latest committed scalar on each call; missing/offline values return `nil`. A handler builds up to eight ordered steps. Nothing is submitted unless the whole body returns successfully. `automation.skip(reason[, observed])` terminates Lua, discards queued steps and records a skipped trace. A plain return without actions creates no trace. In either action branch, choose a device action, registered hook or **Delay** from the same picker. **Add action** appends the next step:

```lua
matter.invoke_action(3, 1, "on_off", "set", {on=true})
automation.delay(30) -- seconds; schedules the next step, does not suspend Lua
matter.invoke_action(3, 1, "on_off", "set", {on=false})
```

Steps may be a Matter action, a registered hook, or a delay of 1–86400 whole seconds. Visual editor drafts accept one action object or an ordered array under `action`; a delay is `{"delay_s":30}`. Arguments are evaluated before execution. A Matter command must receive success before the next step starts; reports, not command replies, confirm device state. Errors and timeouts discard the remaining steps. Delays use monotonic time, even without network time. No task, timer or VM is retained per sleeping rule. The rule ignores retriggers while active; editing, disabling, deleting or rebooting drops unsent steps and never rolls back commands already sent. There are no Lua standard libraries or direct network, file or attribute-write APIs. Limits: 3072 bytes per saved JSON definition, 64 KiB per VM, 12,000 instructions per load or invocation.

### Device activity

**Device activity** and the read/subscribable MCP resource `fabric://devices/activity` show changes to any modeled property, newest first. Rows contain device, endpoint, cluster, property, and the new scalar (`current`); numbers keep their published precision and unit. Long strings are shortened at a UTF-8 boundary and marked `truncated`. The RAM ring defaults to 32 entries (`CONFIG_FABRIC_DEVICE_ACTIVITY_CAPACITY`). Activity and trace rows have one `time` field in Unix seconds (millisecond precision), or `0` when unknown. Activity timestamps mark the board’s observation; trace timestamps mark the start of evaluation. The UI shows **time unknown** for undated rows, even after the clock synchronizes. A subscription snapshot and the first known value after an unknown establish a baseline. A duplicate public value, a change to command capabilities alone, or a local metadata edit adds no row. Activity works without automation and does not infer who caused a change.

### Automation traces

Open **Matter → Automation → Traces** for all retained traces, or **More options → Traces** on a saved rule to filter by its ID. Each trace uses the ID assigned when its run starts (reset on reboot) and records the rule ID, title, trigger, outcome and elapsed time. If several inputs changed together the trigger gives their count and the first change. A skipped visual condition records the unmet requirement and observed value. Failures identify the Lua error or failed action and its position. Editing/removing a running rule records cancellation; an already submitted Matter command cannot be recalled.

The trace ring retains the last `CONFIG_FABRIC_AUTOMATION_TRACE_CAPACITY` traces (default 32). MCP `fabric://automation/traces` returns `{capacity, finished}`, newest completion first; `fabric://automation/traces/{id}` reads a retained summary. Finishing a run invalidates the resource; delays in progress, trigger mismatches, and raw Lua returning without actions do not. Device Activity records observed property changes separately.

### Register a hook

Pass a static array of `fabric_automation_hook_t` to `fabric_automation_init()`. Each registration has a unique name, description, required scalar arguments (`string`, `boolean`, `integer` or `float`), a `try_enqueue` callback and its context. See `examples/demo/main/demo_automation.c` for a working integration. The array and its fields must outlive the automation service. This registers a callable hook, **not** a subscription.

The engine calls the hook on its action worker. Copy the borrowed JSON and enqueue **without waiting**; do not perform speech, network I/O, or wait for queue space. Return `ESP_OK` on acceptance; a full queue or unavailable agent returns an error and stops the remaining steps. Acceptance does not mean speech or other external work has finished.

MCP clients discover hooks in `fabric://automation/hooks`. The visual editor uses the same descriptors to render named inputs. For example, a visual step is `{"hook":"demo.enqueue_note","arguments":{"text":"Door opened"}}`; raw Lua uses `automation.call("demo.enqueue_note", {text="Door opened"})`. The catalog is fixed until restart, independent of the rule list and its notifications. `rule.create({definition})` returns `{rule_id,revision}`. Pass those fields to `rule.update` (with the new definition) or `rule.remove`; stale revisions are rejected. `fabric://automation/rules` lists only saved rules. Listing is serialized with rule edits, not with evaluation; it does not keep a second copy of the definitions in RAM. IDs and revisions survive reboot; recreating a deleted rule produces a different ID. Raw Lua messages and action results are recorded on `fabric://automation/traces`, not on the definition. Only firmware can register callbacks.

## Verification

From the repo root, live tests use Node and `FABRIC_URL` (for example `http://192.168.31.126`) and `FABRIC_TOKEN` (token only):

- `node tests/mcp-stateless.mjs` — discovery, header and version checks, auth, a read-only `device.get` on a commissioned fixture, and independent stream cancellation.
- `npm --prefix tests/mcp-sdk ci --ignore-scripts && npm --prefix tests/mcp-sdk test` — independent hardware test using the official TypeScript SDK 2.4.0 pinned to MCP `2026-07-28`. Set `CONTACT_ID` and `FABRIC_PIPE` for the same disposable endpoint-2 contact fixture. Tests discovery, reads, `device.get`, exact-property notifications and reconnect; toggles and restores the contact.
- `node tests/mcp-sdk/workflow.mjs` — after the SDK install above, leave space for one rule and use a disposable contact and light (`CONTACT_ID`, `CONTACT_EP`, `LIGHT_ID`, `LIGHT_EP`, `FABRIC_PIPE`). Renames the contact, assigns a room, saves a rule, verifies an invalid edit leaves it working, and checks a real contact report through lamp actuation, activity, and completed trace. Restores the identity and fixture states and removes the test rule; history remains visible.
- `FABRIC_ROTATE_TOKEN=1 node tests/token-rotation.mjs` — **rotates the board token and signs out all clients**. Retrieve the replacement with `fabric token` before running further tests.
- `node tests/browser-screenshots.mjs OUTPUT_DIR` — checks device card alignment across rooms and types at 1440, 1200 and 390 px, and captures desktop and mobile editor views in Firefox via WebDriver BiDi. Use the same board URL, token and WebDriver environment as the browser test, with commissioned devices and automation enabled.
- `node tests/browser-sync.mjs` — needs `WEBDRIVER` pointing at geckodriver, a commissioned contact sensor and dimmable light, room for one test rule, and `FABRIC_PIPE` pointing to the fixture's command FIFO. Saves a visual rule via Firefox and verifies two tabs observe the same light change without reload.
- `node tests/mcp-properties.mjs` — changes a fixture light and verifies same-device filtering plus independent stream cancellation.
- `node tests/visual-rules.mjs` — executes frontend-generated rules with a host Lua interpreter (`LUA=/path/to/lua` or `lua` on PATH) and checks the complete saved size.
- `node tests/activity.mjs` — uses a spare slot and a disposable contact fixture to verify trace details, cancellation, slot reuse, and failures; restores the original contact value.
- `node tests/sequence-benchmark.mjs` — requires an isolated empty 32-slot store, synchronized board clock. Measures three batches of distinct clock-triggered rules without depending on Matter traffic with two delays each. UART `batch_us` covers input sampling, Lua and handoff (not action execution); `max_late_us` measures delay deadline to worker resumption, not physical action latency.
- `CONTACT_ID=… LIGHT_ID=… node tests/pipeline-benchmark.mjs 31 6` — reserves free rule slots and pulses the specified disposable contact (endpoint 2) and lamp (endpoint 1). Requires the environmental fixtures, synchronized clock, `FABRIC_PIPE`, and the demo note hook. Measures report-to-report latency from wall timestamps (keep the board clock stable during a round) and checks monotonic run durations for multi-input sequences with two delays; restores the original states and removes only test rules.
- `node tests/minute-benchmark.mjs` — installs short property-plus-clock predicates in available slots, first one then the remaining capacity, measures real synchronized ticks, and removes its own rules. Use `CONFIG_FABRIC_AUTOMATION_TIMING=y` to log worker elapsed microseconds on UART rather than timing HTTP readbacks. Reserve the test slots and keep the fixture stable during measurement.
- `node tests/rules-capacity.mjs fill` — requires all slots empty and the contact FIFO. Fills every slot with a 3072-byte definition, replaces one and exercises all bodies. Reboot the board, wait for fixture reports, then run `node tests/rules-capacity.mjs restore` to check persistence and remove test rules. `clean` removes only the test-owned slots.
- `node tests/reconnect.mjs` — set `FABRIC_FIXTURE` to the disposable multi-endpoint container and `FABRIC_PIPE` to its mounted `actions` FIFO. Pauses the fixture until the board reports it offline, queues a contact change, then resumes it. Checks that the devices return together, the new baseline produces no contact activity, and restoring the contact produces an ordinary activity row. If interrupted while paused, run `docker unpause "$FABRIC_FIXTURE"`.
- `node tests/chipmunk-clusters.mjs` — **changes device states**. Use disposable fixtures on the same fabric. The four-fixture layout below covers the 15 registered cluster IDs; a successful matrix does not assert every optional attribute or vendor behavior.

### Chipmunk fixtures

Use `ghcr.io/sped0n/chipmunk:1.6.1.0-dirty` with host networking and one disk-backed `/tmp` volume per fixture. For the multi-endpoint fixture:

```sh
mkdir -p .test/all
docker run --rm --network host --user "$(id -u):$(id -g)" -v "$PWD/.test/all:/tmp" \
  ghcr.io/sped0n/chipmunk:1.6.1.0-dirty all-devices-app --discriminator 3671 --app-pipe /tmp/actions \
  --device dimmable-light:1 --device contact-sensor:2 --device pressure-sensor:3 \
  --device temperature-sensor:4 --device humidity-sensor:5 --device light-sensor:6 \
  --device occupancy-sensor:7 --device fan:8 --device robotic-vacuum-cleaner:9 --device power-source:10
```

Add `chip-lighting-app --secured-device-port 5542 --discriminator 3621`, `chip-rvc-app --secured-device-port 5543 --discriminator 3602 --app-pipe /tmp/actions`, and `thermostat-app --secured-device-port 5544 --discriminator 3553` in separate containers. Commission with each fixture's **QR payload** (manual codes can share a short discriminator). The RVC must be ready to clean; if a previous run left it seeking its charger, simulate docking/charging on its own FIFO before repeating. Use `chip-tool discover commissionables` as an independent discovery check, not to commission the fixtures instead of the board.

### Emulator

From `examples/demo`, use a separate build directory to avoid flashing the contract test by accident:

```sh
idf.py -B build-contract -DIDF_TARGET=esp32s31 -DFABRIC_MODEL_TEST=ON build merge-bin --output "$PWD/build-contract/test.bin"
esp-emu --chip esp32s31 --firmware build-contract/test.bin --timeout 20 --exit-on 'PASS: pressure'
```

The contract test checks real TLV reports, pressure units, threshold crossings and AND gates, atomic report discard, change signals and property reads, Lua rule restore and invalid-edit rejection, and cJSON allocations in PSRAM. The app installs the allocator hooks before starting any cJSON users. For per-request allocation counts, peak heap and retained rule memory, see the [end-to-end heap profile](components/local_fabric/manager/data_model/README.md#end-to-end-heap-profile-esp32-s31-emulator).
