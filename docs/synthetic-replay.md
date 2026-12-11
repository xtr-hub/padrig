# Synthetic input timeline replay

`scripts/timeline_replay.py` turns a padrig JSONL scenario into a flat, timestamped
synthetic input timeline. It is a small Python 3 standard-library helper (no third-party
packages) for bridging scenarios to external input injectors, test harnesses, or FIFOs.

The C toolkit (`build/padrig`) remains the primary player and stays dependency-free; this
script is optional tooling for hosts that prefer a simple line-oriented JSON event feed.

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
| `--out PATH` | Output file, FIFO, or `-` for stdout (default). |
| `--realtime` | Sleep until each event's `at_ms` before writing it (default writes immediately). |
| `--speed F` | Playback speed multiplier for `--realtime` (default `1.0`). |
| `--offset-ms N` | Constant delay added to every `at_ms` (useful for startup time). |
| `--check` | Validate only; write nothing. |

## Timeline format

Each line is one flat JSON object. `at_ms` is the scheduled offset in milliseconds
(`t * 1000 / speed + offset_ms`):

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
| `key` | `button`, `pressed` (`0`/`1`) | `press`, `release` and `button` flatten to explicit key edges. |
| `trigger` | `axis` (`LT`/`RT`), `value` (`0..255`) | Absolute trigger value. |
| `stick` | `stick` (`left`/`right`), `x`, `y` (`-1..1`) | Absolute stick position, up/right positive. |
| `neutral` | — | Zero buttons, triggers and sticks. |

The timeline is transport-agnostic: write it to a file, stdout, a pipe, or a FIFO and
let a small adapter translate button names/axes into whatever injector or host API you
target. No vendor-specific identifiers, device paths, or credentials belong in scenarios.

See also: `docs/scenario-format.md`, `docs/protocol.md`, and `examples/synthetic_gates.jsonl`.
