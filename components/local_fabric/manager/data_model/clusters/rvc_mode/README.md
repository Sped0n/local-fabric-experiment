# RVC Mode

Matter clusters `0x0054` and `0x0055` are published as `rvc_run_mode` and `rvc_clean_mode`. Both use the same JSON shape. Each reported choice has a device-specific numeric ID for commands, a label for display, and Matter tags for meaning. Both the property enum and the action argument enum expose the same choices.

```json
{
  "properties": {
    "mode": {"value": 1, "label": "Cleaning"}
  },
  "actions": {
    "set_mode": {
      "arguments": {
        "mode": {"type": "integer", "min": 0, "max": 255,
                 "enum": [{"value": 0, "label": "Idle", "tags": ["idle"]},
                          {"value": 1, "label": "Cleaning", "tags": ["cleaning"]}]}
      }
    }
  }
}
```

- `mode.value` is `null` until reported. Unknown current modes display `Mode N`.
- `set_mode` is advertised after a nonempty `SupportedModes` report. Lists use
  dynamically allocated storage and support every distinct 8-bit mode ID.
- Labels retain up to 64 UTF-8 bytes. Tags retain the reported order, up to eight per option.
  Standard tags use lowercase names (e.g. `cleaning` in run mode, `mop` in clean mode).
  Unknown standard tags use `0xNNNN`; vendor tags use `0xVVVV:0xNNNN` (vendor ID, tag ID).
  An empty tag list stays empty; neither the ID nor the label implies a tag.
- Identical choices are deduplicated. Conflicting duplicate IDs,
  invalid labels, and decoding/allocation failures leave prior mode metadata intact.
- Invocations validate the ID against the reported choices and call `ChangeToMode`.
