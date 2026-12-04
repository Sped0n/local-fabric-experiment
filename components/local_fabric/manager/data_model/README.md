# Device model

Manager commits a whole successful CHIP report before waking subscribers. The initial Descriptor report resolves logical devices and endpoint groups. Incremental reports update adapter scalars and immutable metadata in one locked commit. The model keeps native precision but notifies consumers about differences in the public cluster (properties, schemas or actions). Only changed public property values go to Device activity. Each initial report starts fresh: missing values are not carried forward from an earlier subscription. Comparing property values does not build JSON objects. Subscribers independently acquire their current views. A gap establishes a new baseline; there is no event replay.

Device identifiers are durable; live properties are not. Reconnects write NVS only if the persisted identities or next device ID change. A failed report commit does not publish the replacement or consume device IDs. Once Core removes a node, all its logical devices disappear from the live directory even if saving that directory fails. Only the directory save is retried; Manager also reconciles restored identities against Core membership before serving them. Other nodes retain their subscriptions. See [SCHEMA.md](SCHEMA.md) for capability and action contracts.

### Report cost on ESP32-S31

Only initial reports allocate discovery data. Ordinary reports ignore DeviceTypeList, ServerList and PartsList; a valid TagList stages only the affected endpoint name. Names and values commit together. Two cluster entries fit in the report itself. Larger transactions grow on demand up to the configured endpoint and cluster limits. Old and new public values use the same adapter as a client read; only static schema keys, type names and units are borrowed. Device-provided text is still owned.

Historical board medians, before descriptor allocation became conditional and adapters exposed typed properties, over 24 contact toggles of the commissioned multi-endpoint fixture, each verified by an MCP read. Report begin includes allocation and initialization. JSON counts and allocator time cover the reporting task during commit, not HTTP, radio, or whole-system heap traffic. Profiling hooks were removed from the shipping build.

| Contact report | Original | Compact report | Compact report + JSON changes |
|---|---:|---:|---:|
| Transaction bytes | 103,088 | 3,376 | 3,376 |
| Report begin (µs) | 949 | 13 | 13 |
| JSON allocation calls / requested bytes | 24 / 568 | 24 / 568 | 6 / 240 |
| Time in JSON allocator (µs) | 106 | 97 | 25 |
| Commit (µs) | 605 | 559 | 414 |

The ESP32-S31 emulator contract benchmark alternates two readings over 32 reports per cluster. Time includes allocation, decoding, commit and cleanup; memory is the largest temporary PSRAM drop in a single report, not total board RAM.

| Report | Mean time, before → after | Peak temporary PSRAM, before → after |
|---|---:|---:|
| Temperature measurement | 93 → 24 µs | 4,080 → 236 B |
| Thermostat | 285 → 36 µs | 5,812 → 236 B |

### End-to-end heap profile (ESP32-S31 emulator)

Compared with `4d59409` using the same firmware fixture: one device with four clusters, one saved rule and a full 32-row activity history. Each request goes over a persistent, authenticated loopback HTTP connection. The IDF allocation hook counts all requested bytes on the HTTP task, not just cJSON. Calls and bytes are means over eight reads after warm-up. Peak is the largest drop in free heap during a read, including both client and server. These are not Wi-Fi latency measurements.

| Resource | Allocations/read | Requested bytes/read | Peak internal bytes | Peak PSRAM bytes |
|---|---:|---:|---:|---:|
| Device metadata | 53 → 50 | 6,506 → 6,152 | 4,052 → 3,772 | 1,204 → 1,320 |
| Device state | 121 → 98 | 12,280 → 10,269 | 5,048 → 3,844 | 3,840 → 3,656 |
| Thermostat property | 72 → 69 | 7,648 → 7,279 | 4,088 → 3,908 | 1,808 → 1,792 |
| Activity | 64 → 61 | 32,251 → 27,104 | 17,984 → 13,128 | 13,740 → 13,468 |
| Saved rules | 55 → 52 | 7,942 → 7,311 | 4,288 → 3,868 | 2,012 → 1,996 |

With 32 saved definitions of 3,072 bytes each, five emulator list reads held the evaluation mutex for a median of 25.5 ms. Rule lists now take only the storage mutex; median read time remained 25.5 ms. Writers serialize with readers and take the evaluation mutex only to install the committed rule.

The five resource payloads were byte-identical. MCP quotes text directly into the final reply and releases the resource before sending. Small metadata reads use 116 more peak PSRAM bytes in exchange for lower internal usage. Full-state reads also avoid allocating the envelope for each cluster.

A second workload sent eight pressure reports. Each ran Lua, read a thermostat scalar and completed a hook. Evaluation-worker allocations fell from 147 to 129 per run (6,908 → 6,223 requested bytes); whole-pipeline peak PSRAM fell from 6,252 to 5,820 bytes. Eight disabled rules with ~1.5 KiB Lua bodies retained 14,612 → 2,284 PSRAM bytes. Disabled rules are still validated and stored in full; enabling one loads its executable source into RAM.

To reproduce from `examples/demo`, use a separate build directory and SDK configuration. Do not flash the profile fixture.

```sh
idf.py -B build-heap -DFABRIC_MODEL_TEST=ON -DFABRIC_MCP_HEAP_PROFILE=ON \
  -DSDKCONFIG="$PWD/build-heap/sdkconfig" -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;../../tests/sdkconfig.heap" \
  build merge-bin --output "$PWD/build-heap/test.bin"
esp-emu --chip esp32s31 --firmware build-heap/test.bin --timeout 45 --exit-on 'PASS: MCP heap profile'
```

### MCP and automation flows (ESP32-S31, 13 devices)

Medians of 12 reads per resource. Allocations count cJSON calls in the MCP handler; bytes are cumulative requests, not peak heap. Board time is dispatch through reply construction, excluding network transmission. Request parsing, the final transport buffer, the activity snapshot and allocations on other tasks are outside the allocator counter.

| Resource | Allocations before → after | Requested bytes | Board time (ms) |
| --- | ---: | ---: | ---: |
| Device metadata | 154 → 3 | 7,940 → 3,610 | 2.36 → 0.60 |
| Full device state | 719 → 523 | 64,243 → 41,777 | 22.16 → 9.46 |
| Thermostat property | 72 → 37 | 3,025 → 1,629 | 1.83 → 1.30 |
| Activity (32 entries) | 503 → 2 | 34,923 → 9,272 | 7.85 → 1.55 |
| Finished runs (32 entries) | 656 → 2 | 56,708 → 13,026 | 16.72 → 3.13 |
| Tool discovery | 491 → 266 | 24,319 → 24,062 | 6.51 → 3.22 |

Full-state reads copy the current devices, endpoints and clusters under the manager lock, retain immutable adapter metadata, then encode outside the lock. With two continuous full-state readers and 72 verified contact changes, the p95 read lock hold fell from 9.14 ms to 1.48 ms. The report path’s combined p95 wait to sample committed state and acquire the commit lock fell from 5.30 ms to 0.039 ms. Most contention was during sampling, not commit. On this 13-device, 13-endpoint, 19-cluster fixture the copy costs 4,136 bytes of temporary array storage per concurrent full-state read (excludes allocator overhead). Metadata-only reads do not make this copy.

The handler assembles one reply buffer. History and topology writers no longer retain a JSON tree for the entire result; cluster schemas are still built one cluster at a time. Exact property reads encode only the requested descriptor, with no sibling properties or action schemas. There is no response cache or persistent pool.

The workload also exercised rule save/remove, identity writes, device and trace details, rule and action listings, exact subscriptions, and action-to-report delivery. Across 34 contact changes driving a light, median end-to-end time was 284 → 276 ms (p95 305 → 309 ms): no clear change in device latency. A separate VM probe measured 119 allocation/reallocation calls, 4,511 B peak live Lua memory and 0.48 ms in allocation out of 3.44 ms per invocation of that rule. This does not measure all CHIP, NVS or network stack allocations.
