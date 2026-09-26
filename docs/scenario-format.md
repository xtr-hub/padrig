# Scenario format

A scenario is a UTF-8 text file with one flat JSON object per line (JSONL).
Blank lines and lines whose first non-space character is `#` are ignored.
Timestamps are seconds from playback start and must be non-negative and
non-decreasing. Playback is deterministic: when `--realtime` is omitted, all events
are delivered as fast as possible; with `--realtime`, the player sleeps until each
event's `t / speed`.

## Operations

| `op` | Required fields | Optional | Effect |
| --- | --- | --- | --- |
| `connect` | — | `index` (0..3, default 0) | Mark device connected and emit connect. |
| `disconnect` | — | `index` | Emit disconnect and reset state to neutral. |
| `press` | `button` | — | Press a button, emit update. |
| `release` | `button` | — | Release a button, emit update. |
| `button` | `button`, `pressed` (bool) | — | Set a button to an absolute state. |
| `trigger` | `axis` (`LT`/`RT`), `value` (0..255) | — | Set trigger value. |
| `stick` | `stick` (`left`/`right`), `x`, `y` (-1.0..1.0) | — | Set stick axes; up/right positive. |
| `neutral` | — | — | Zero all buttons, triggers, and sticks. |

Updates while disconnected are ignored (no backend update is emitted).

## Button names

Case-insensitive; aliases:

| Canonical | Aliases | Bit |
| --- | --- | --- |
| `DPAD_UP` | `UP` | `0x0001` |
| `DPAD_DOWN` | `DOWN` | `0x0002` |
| `DPAD_LEFT` | `LEFT` | `0x0004` |
| `DPAD_RIGHT` | `RIGHT` | `0x0008` |
| `START` | `MENU` | `0x0010` |
| `BACK` | `SELECT`, `VIEW` | `0x0020` |
| `L3` | `LEFT_STICK` | `0x0040` |
| `R3` | `RIGHT_STICK` | `0x0080` |
| `LB` | `L1`, `LEFT_SHOULDER` | `0x0100` |
| `RB` | `R1`, `RIGHT_SHOULDER` | `0x0200` |
| `GUIDE` | `HOME` | `0x0400` (extension bit) |
| `A` | — | `0x1000` |
| `B` | — | `0x2000` |
| `X` | — | `0x4000` |
| `Y` | — | `0x8000` |

## Axis conversion

Unit values are clamped to `[-1.0, 1.0]` and rounded half away from zero:
negative values scale by `32768`, positive values by `32767` (so `1.0 -> 32767`,
`-1.0 -> -32768`).

## Examples

See `examples/press_a.jsonl`, `examples/demo.jsonl`, `examples/walk_and_jump.jsonl`,
and `config/scenario.schema.json` for a machine-readable schema.
