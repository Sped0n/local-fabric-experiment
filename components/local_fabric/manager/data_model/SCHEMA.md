# Local Fabric data-model schema

## Identity and topology

- `device_id`: stable, persisted, nonzero `uint32_t`; independent of topology.
- Matter node IDs, root endpoints, parent links, aggregators, numeric cluster IDs,
  and raw device-type IDs are private.
- Endpoint 0 is administrative. Public endpoint keys are decimal endpoint IDs.
- Each direct aggregator child starts a device. Non-aggregator descendants belong
  to that device. Standalone roots form devices directly.
- Nested composition is supported. Cycles and ambiguous multiple non-root
  parents are rejected.
- `type` is presentation metadata derived from Matter DeviceType IDs. Cluster
  availability comes from each endpoint's ServerList, independently of `type`.

## Device JSON

Both aggregate views are keyed by stable device ID. Metadata contains identity; state contains availability and endpoints. For example, the metadata view is:

```json
{"devices":{"7":{"type":"light","name":"Desk light","room":"Office"}}}
```

A single device detail combines both views and includes the ID:

```json
{
  "device_id": 7,
  "type": "light",
  "name": "Desk light",
  "room": "Office",
  "online": true,
  "endpoints": {
    "2": {
      "name": "Endpoint 2",
      "clusters": {
        "level_control": {
          "properties": {
            "level_percent": {"type": "number", "value": 65, "unit": "percent", "min": 0, "max": 100, "step": 1}
          },
          "actions": {
            "set_level": {
              "arguments": {
                "level_percent": {
                  "type": "integer", "min": 1, "max": 100, "unit": "percent"
                }
              }
            }
          }
        }
      }
    }
  }
}
```

- Device `name` and `room` are user-selected.
- Endpoint names come from Descriptor TagList labels, then recognized standard
  location/position tags, with `Endpoint N` as fallback. They may change with
  reports and do not determine identity or validity.
- Each cluster contains `properties` and `actions` maps. A missing property is not an exposed capability. A present property with `value: null` has no known reading; a single-property read also returns a null value while offline.
- Each property declares its semantic `type` (boolean, number, enum, or string) even when its `value` is unknown. Enums can advertise choices as strings or numeric `{value,label}` entries. Use the machine value for comparisons. Do not infer readable states from the actions.
- Numbers declare `min`, `max`, `step` and a machine `unit`. Published values are rounded to the same grid used for visual thresholds: whole lux, whole hPa, 0.1 °C, 0.1% RH, or 0.5% battery. Native Matter report precision is unchanged. Thermostat setpoint commands reject values off the 0.1 °C grid; reported limits and deadband further constrain writes.


## Actions

- Address: `(device_id, endpoint_id, cluster, action)`.
- `arguments_json` contains exactly the advertised arguments: all are required;
  unknown arguments are rejected. No-input actions advertise `arguments: {}`.
- Argument `type`: `boolean`, `integer`, `number`, or `string`.
- Optional metadata: numeric `min`/`max`, machine `unit`, and `enum`.
- String enums contain strings. Numeric mode enums contain
  `{"value": <integer>, "label": <string>}` entries.
- Action availability, bounds, and enum choices depend on reported capabilities.
- Property state updates come from committed reports, not action completion.

## Observations

Manager signals changed device IDs without constructing snapshots. Read one semantic property by path; its descriptor is owned by the caller. Automation compares the latest committed values. Initial, offline, and replacement observations establish a baseline; short transitions between reads may be missed.

## Cluster contracts

| Cluster key | Properties, actions, and limits |
| --- | --- |
| `on_off` | [On/Off](clusters/on_off/README.md) |
| `level_control` | [Level Control](clusters/level_control/README.md) |
| `color_control` | [Color Control](clusters/color_control/README.md) |
| `temperature_measurement` | [Temperature](clusters/temperature_measurement/README.md) |
| `relative_humidity_measurement` | [Humidity](clusters/relative_humidity_measurement/README.md) |
| `illuminance_measurement` | [Illuminance](clusters/illuminance_measurement/README.md) |
| `occupancy_sensing` | [Occupancy](clusters/occupancy_sensing/README.md) |
| `boolean_state` | [Boolean State](clusters/boolean_state/README.md) |
| `pressure_measurement` | [Pressure](clusters/pressure_measurement/README.md) |
| `power_source` | [Power Source](clusters/power_source/README.md) |
| `thermostat` | [Thermostat](clusters/thermostat/README.md) |
| `fan_control` | [Fan Control](clusters/fan_control/README.md) |
| `rvc_run_mode`, `rvc_clean_mode` | [RVC Mode](clusters/rvc_mode/README.md) |
| `rvc_operational_state` | [RVC Operational State](clusters/rvc_operational_state/README.md) |
