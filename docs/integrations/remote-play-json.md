# Integration note: XInput-style remote-play JSON channels

Some remote-play clients carry gamepad state as compact JSON objects with
`gpd_connect` / `gpd_update` / `gpd_disconnect` actions. `padrig` is not tied to
any such client, but its wire JSON (see [`../protocol.md`](../protocol.md)) is
intentionally compatible with this shape:

```json
{"action":"gpd_connect","index":0}
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":128,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
{"action":"gpd_disconnect","index":0}
```

Typical uses:

- **Protocol regression tests** — `padrig play --scenario examples/gate_matrix.jsonl --backend jsonl`
  emits a deterministic stream covering buttons, triggers and sticks. Compare
  it against a captured/expected trace or send it to a listener with
  `--backend inject:/tmp/test.sock`.
- **Finding missing input on a remote-play client** — reproduce a press with a
  synthetic event instead of physical hardware. `examples/gate_matrix.jsonl`
  covers every standard button bit plus guide/L3/R3; field names match the
  XInput-style layout (`buttons` bitmask, `left_trigger`/`right_trigger`,
  `left_thumb_x`/`y`, `right_thumb_x`/`y`).
- **Full-stack virtual controller tests** — `padrig play --scenario ... --backend ojd --realtime`
  publishes a real macOS virtual Xbox-style gamepad through a running
  OpenJoystickDriver app. Applications that enumerate `GCController` see it as
  an Xbox Wireless Controller and receive real controller callbacks, without
  modifying the application under test. Setup, profiles and the token
  environment variable are documented in [`../backends.md`](../backends.md).
  Add `--repeat N` or `--loop` to keep a deterministic sweep running while
  observing the application or remote-play host; see
  [`../verification.md`](../verification.md) for a layered verification
  playbook.
- **Stick/trigger conventions** — XInput Y positive is up; triggers are 0..255;
  stick axes are signed 16-bit integers (`-32768..32767`). The `ojd` backend
  negates Y for OJD frames, whose Y axis is positive down.

Limits: `padrig` only generates scenario input and wire JSON. It does not inject
into, patch, or debug a specific application; doing that safely (copies,
signing, entitlements, TCC) is the responsibility of the integrating harness.
Keep device IDs, account data, tokens, private log paths, and vendor binaries
out of this repository.
