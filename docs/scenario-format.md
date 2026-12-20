# Scenario format: JSONL

A scenario is a UTF-8 text file with one flat JSON object per line. Blank
lines and lines whose first non-space character is `#` are comments and are
ignored. The machine-readable schema lives in
[`config/scenario.schema.json`](../config/scenario.schema.json).

## Common fields

| Field   | Type   | Rules |
|---------|--------|-------|
| `t`     | number | seconds, >= 0, non-decreasing across the file; backwards timestamps fail with a line number |
| `op`    | string | one of `connect`, `disconnect`, `press`, `release`, `button`, `trigger`, `stick`, `neutral` |
| `index` | integer | 0 to 3, optional, default 0; selects the device index on `connect`. The wire `gpd_disconnect` carries the connected device index; a `disconnect` event's own `index` is ignored by `play` |

The parser reads flat objects only. Extra fields are ignored. Unknown `op` values, non-finite numbers, fractional `index` values,
and bad ranges are rejected with a line number. Each line must be at most 4094
bytes excluding the newline; longer lines and lines with embedded NUL bytes fail
with a line number. Trigger axis and stick tokens
are case-sensitive; accepted spellings are listed below.

## Operations

| `op` | Extra fields | Meaning |
|------|--------------|---------|
| `connect` | `index`, optional | marks the device connected, selects its index, and preserves input state |
| `disconnect` | `index`, optional | marks the device disconnected and resets input state to neutral |
| `neutral` | none | clears buttons, triggers and sticks to zero |
| `press` / `release` | `button` | sets or clears one button bit |
| `button` | `button`, `pressed` boolean | absolute button state |
| `trigger` | `axis`: `LT` or `lt` or `left`, or `RT` or `rt` or `right`; `value`: 0 to 255, rounded | sets one analog trigger |
| `stick` | `stick`: `left`, `right`, `L`, or `R`; `x` and `y`: -1.0 to 1.0 | sets stick axes; rounding is half away from zero |

Inputs are ignored and state stays unchanged while the device is disconnected.
When connected, the input ops above emit an update. On the first pass the CLI
passes scenario timestamps unchanged to backend callbacks; `--realtime` controls
pacing, and `--speed` scales it and turns on realtime pacing. `--repeat N` and
`--loop` add a per-pass offset so timestamps continue forward. Each pass starts
from a neutral device; `--loop` requires a scenario spanning at least a microsecond. See
[`verification.md`](verification.md) for playback workflows.

### Button names

Canonical names: `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT`, `START`,
`BACK`, `L3`, `R3`, `LB`, `RB`, `GUIDE`, `A`, `B`, `X`, `Y`.

Accepted aliases are case-insensitive. `L1` and `LEFT_SHOULDER` map to LB,
`R1` and `RIGHT_SHOULDER` to RB, `SELECT` and `VIEW` to BACK, `MENU` to START,
`HOME` to GUIDE, `LEFT_STICK` to L3, `RIGHT_STICK` to R3, and `UP`, `DOWN`,
`LEFT`, `RIGHT` to D-pad directions.

## Example

```json
{"t":0.000,"op":"connect","index":0}
{"t":0.050,"op":"neutral"}
{"t":0.100,"op":"press","button":"A"}
{"t":0.250,"op":"release","button":"A"}
{"t":0.300,"op":"trigger","axis":"LT","value":128}
{"t":0.400,"op":"stick","stick":"left","x":0.75,"y":-0.25}
{"t":0.500,"op":"neutral"}
{"t":0.600,"op":"disconnect","index":0}
```

Ready-to-run scenarios live in [`examples/`](../examples):

- `press_a.jsonl`: minimal press/release, trigger, and stick
- `demo.jsonl`: 12-event tour
- `synthetic_gates.jsonl`: trigger and stick sweep
- `gate_matrix.jsonl`: every canonical button, both triggers, and each stick
  moved up, down, left, and right
- `walk_and_jump.jsonl`: small gameplay-like sequence

`make test` validates `examples/press_a.jsonl` through the CLI, and the unit
tests cover one example per operation.

Control mapping: see [docs/remapping.md](remapping.md) (`--remap`,
`--remap-file`, and `padrig remap`).
