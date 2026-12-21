# Integration note: XInput-style remote-play JSON channels

Some remote-play clients carry gamepad state as compact JSON objects with
`gpd_connect`, `gpd_update`, and `gpd_disconnect` actions. The padrig wire JSON
(see [`../protocol.md`](../protocol.md)) uses this shape:

```json
{"action":"gpd_connect","index":0}
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":128,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
{"action":"gpd_disconnect","index":0}
```

Typical uses:

- Protocol regression tests: `padrig play --scenario examples/gate_matrix.jsonl --backend jsonl`
  emits a deterministic stream covering buttons, triggers, and sticks. Compare
  it against a captured or expected trace, or send it to a listener with
  `--backend inject:/tmp/test.sock`.
- Finding missing input on a remote-play client: reproduce a press with a
  synthetic event. `examples/gate_matrix.jsonl`
  covers every mapped button (including D-pad directions and Guide/L3/R3); its
  field names match the XInput-style layout (`buttons` bitmask,
  `left_trigger`/`right_trigger`, `left_thumb_x`/`y`, `right_thumb_x`/`y`).
- Full-stack virtual controller tests: `padrig play --scenario ... --backend ojd --realtime`
  publishes a real macOS virtual Xbox-style gamepad through a running
  OpenJoystickDriver app. Applications that enumerate `GCController` see it as
  `GCXboxGamepad`, while macOS lists it as Xbox Wireless Controller. Setup,
  profiles, and the token environment variable are documented in
  [`../backends.md`](../backends.md). On Windows, `--backend vigem` publishes a
  virtual Xbox 360 pad through the
  [ViGEmBus driver](https://github.com/nefarius/ViGEmBus/releases) instead. Add `--repeat N` or `--loop` to keep a
  deterministic sweep running while you observe the application or remote-play
  host; see [`../verification.md`](../verification.md) for the layer-by-layer
  checks.
- Stick/trigger conventions: XInput Y positive is up; triggers are 0..255; stick
  axes are signed 16-bit integers (-32768 to 32767). The ojd backend negates Y
  for OJD frames, whose Y axis is positive down.

Scope: scenario playback, wire JSON output, and OJD/vigem virtual-gamepad publishing.
For the ojd path, OJD owns entitlements and TCC. The iohid path requires
Apple's restricted entitlement in the consuming build. Repository files contain
only generic synthetic fixtures.
