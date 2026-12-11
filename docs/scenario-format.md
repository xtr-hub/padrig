# Scenario format (JSONL)

A scenario is a UTF-8 text file with **one flat JSON object per line**. Blank
lines and lines whose first non-space character is `#` are comments and are
ignored. The machine-readable schema lives in
[`config/scenario.schema.json`](../config/scenario.schema.json).

## Common fields

| Field   | Type   | Rules |
|---------|--------|-------|
| `t`     | number | seconds, `>= 0`, non-decreasing across the file (going backwards is a line-numbered error) |
| `op`    | string | one of `connect`, `disconnect`, `press`, `release`, `button`, `trigger`, `stick`, `neutral` |
| `index` | integer | `0..3`, optional; used by `connect` (default 0) |

The parser is intentionally minimal and dependency-free: flat objects only,
no nested JSON, no arrays. Unknown `op` values are rejected with the line number.

## Operations

| `op` | Extra fields | Meaning |
|------|--------------|---------|
| `connect` | `index` (optional) | marks the device connected and selects its index; does not clear state |
| `disconnect` | – | marks the device disconnected and resets input state to neutral |
| `neutral` | – | clears buttons, triggers and sticks to zero |
| `press` / `release` | `button` | sets/clears one button bit |
| `button` | `button`, `pressed` (boolean) | absolute button state |
| `trigger` | `axis` (`LT`/`RT`/`left`/`right`), `value` (`0..255`, rounded) | sets one analog trigger |
| `stick` | `stick` (`left`/`right`/`L`/`R`), `x`, `y` (`-1.0..1.0`) | sets stick axes; rounding is half away from zero |

Inputs are ignored (state unchanged) while the device is disconnected.
`press`/`release`/`button`/`trigger`/`stick`/`neutral` events emit an update
when the device is connected. During the first pass the CLI passes the scenario
timestamp unchanged to backend callbacks; `--realtime` controls pacing and
`--speed` scales it. `--repeat N` and `--loop` offset each later pass by the
scenario's final timestamp so timestamps continue instead of going backwards;
`--loop` requires a positive final timestamp. See
[`verification.md`](verification.md) for playback and verification workflows.

### Button names

Canonical names: `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT`, `START`,
`BACK`, `L3`, `R3`, `LB`, `RB`, `GUIDE`, `A`, `B`, `X`, `Y`.

Accepted aliases (case-insensitive): `L1`/`LEFT_SHOULDER` → LB,
`R1`/`RIGHT_SHOULDER` → RB, `SELECT`/`VIEW` → BACK, `MENU` → START,
`HOME` → GUIDE, `LEFT_STICK` → L3, `RIGHT_STICK` → R3, `UP`/`DOWN`/`LEFT`/`RIGHT`
→ D-pad directions.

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

- `press_a.jsonl` — minimal press/release + trigger + stick
- `demo.jsonl` — README quick-start demo
- `gate_matrix.jsonl` — deterministic matrix covering all mapped buttons
  (including all four D-pad directions), both triggers, and both sticks in all
  four directions; useful as a reusable "scenario injection" input for
  gate/integration tests

`make test` validates `examples/press_a.jsonl` through the CLI, and the unit
tests cover one example per operation.

To apply a control mapping while validating, playing, or rewriting a scenario,
see [docs/remapping.md](remapping.md) (`--remap`, `--remap-file`, and
`padrig remap`).
