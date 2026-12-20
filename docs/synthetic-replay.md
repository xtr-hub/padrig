# Synthetic input timeline replay

`scripts/timeline_replay.py` flattens a padrig scenario into one timestamped
JSON object per line. Requires Python 3. Its `--check` is a convenience, not the
security boundary: a strict JSON decoder that tolerates nested objects and
case-insensitive axis/stick tokens, yet rejects a few lax inputs C accepts
(trailing commas, internal `\v`/`\f`). `padrig validate` is the authority.

## Usage

```sh
# validate and print the timeline
python3 scripts/timeline_replay.py --scenario examples/demo.jsonl

# write a timeline file
python3 scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl \
    --out build/synthetic_gates.timeline.jsonl

# replay in real time into a FIFO read by an external bridge
mkfifo build/replay.fifo
python3 scripts/timeline_replay.py --scenario examples/demo.jsonl \
    --realtime --out build/replay.fifo
```

Options:

| Option | Meaning |
| --- | --- |
| `--scenario FILE` | Input scenario in the documented JSONL format. |
| `--out PATH` | Output file, FIFO, or `-` for stdout. Defaults to stdout. |
| `--realtime` | Sleep until each event's `at_ms` before writing it. Without this flag events are written immediately. |
| `--speed F` | Time scale applied to every `at_ms`, and to pacing with `--realtime`. Default 1.0. |
| `--offset-ms N` | Constant delay added to every `at_ms`. |
| `--check` | Validate only; do not emit a timeline. |

## Timeline format

Each line is one flat JSON object. `at_ms` is the scheduled offset rounded half
away from zero to the nearest millisecond, where `at_ms = t * 1000 / speed + offset_ms`:

```json
{"at_ms":0,"op":"connect","index":0}
{"at_ms":150,"op":"key","button":"A","pressed":1}
{"at_ms":300,"op":"key","button":"A","pressed":0}
{"at_ms":450,"op":"trigger","axis":"RT","value":180}
{"at_ms":750,"op":"stick","stick":"left","x":0.75,"y":-0.25}
{"at_ms":900,"op":"neutral"}
{"at_ms":1000,"op":"disconnect","index":0}
```

Ops:

| `op` | Fields | Notes |
| --- | --- | --- |
| `connect` | `index` | Emitted from `connect`. |
| `disconnect` | `index` | Emitted from `disconnect`. |
| `key` | `button`, `pressed` set to 0 or 1 | `press`, `release` and `button` become explicit key events. |
| `trigger` | `axis` set to `LT` or `RT`, `value` in 0 to 255 | Absolute trigger value, rounded half away from zero. |
| `stick` | `stick` set to `left` or `right`, `x` and `y` in -1 to 1 | Absolute stick position, up and right positive. |
| `neutral` | none | Zero buttons, triggers and sticks. |

Output targets: file, stdout, pipe, or FIFO.

See also: `docs/scenario-format.md`, `docs/protocol.md`, and `examples/synthetic_gates.jsonl`.
