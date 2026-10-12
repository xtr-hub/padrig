# vpad — Virtual Gamepad Lab for macOS

`vpad` is a small, dependency-free C toolkit and command-line utility for **defining, validating, replaying, and exporting synthetic gamepad input** on macOS. It is designed to be useful anywhere you need deterministic controller input without a physical gamepad:

- automated tests for games, emulators, remote-play clients, and input bridges
- reproducible bug reports ("press A at t=0.2s, hold LT at 40% for 500ms")
- a single scenario file that can be rendered as human-readable traces, XInput-style JSON, UDP datagrams, or a macOS HID device

> Status: early-stage / experimental. The core state machine, scenario player, and dump/JSONL/UDP backends are functional and covered by tests. The native `iohid` backend is experimental and depends on macOS Input Monitoring / HID entitlements (see [docs/backends.md](docs/backends.md)).

## Why this exists

Debugging controller input through remote-play software is painful: input is invisible, timing-sensitive, and tied to physical hardware. `vpad` separates the problem into two reusable pieces:

1. a **portable virtual gamepad model** (buttons, triggers, sticks, XInput-style bitmasks and JSON)
2. **scenario playback** with a pluggable backend (trace, JSONL, UDP, native HID)

The same scenario can drive a dry-run trace in CI, a UDP test harness on another machine, or (with the required entitlements) a virtual HID device on macOS.

## Features

- Zero third-party dependencies; plain C99 and POSIX.
- Architecture and contribution rules live in [ARCHITECTURE.md](ARCHITECTURE.md) and
  [CONTRIBUTING.md](CONTRIBUTING.md). Read them before changing code.
- Xbox-style layout: A/B/X/Y, bumpers, triggers, sticks, D-pad, Back/Start/Guide/L3/R3.
- XInput-compatible button bitmask (`A=0x1000`, `B=0x2000`, `X=0x4000`, `Y=0x8000`, …).
- JSONL scenario format with timestamps and validation.
- Backends:
  - `dump` — human-readable trace
  - `jsonl` — newline-delimited protocol JSON (`gpd_connect` / `gpd_update` / `gpd_disconnect`)
  - `udp` — send the same JSON datagrams to a host/port
  - `inject` — send the same JSON lines to a UNIX stream socket (local scenario injection)
  - `iohid` — experimental `IOHIDUserDevice` virtual gamepad (macOS)
  - `null` — no-op sink
- Built-in `demo`, `validate`, `play`, `backends`, and `doctor` commands.
- `scripts/timeline_replay.py` — optional Python 3 stdlib helper that flattens a
  scenario into a timed synthetic input timeline (file, stdout, or FIFO). See
  [docs/synthetic-replay.md](docs/synthetic-replay.md).
- Unit tests + GitHub Actions workflow.

## Quick start

Requirements: macOS or Linux with a C99 compiler and `make`.

```sh
make
make test

# list backends
./build/vpad backends

# validate a scenario
./build/vpad validate --scenario examples/press_a.jsonl

# dry-run trace (no timing delay)
./build/vpad play --scenario examples/press_a.jsonl --backend dump

# emit protocol JSON lines
./build/vpad play --scenario examples/press_a.jsonl --backend jsonl

# play in real time
./build/vpad play --scenario examples/demo.jsonl --backend dump --realtime

# send to a local UDP listener
./build/vpad play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876

# inject wire JSON lines into a local UNIX stream socket listener
./build/vpad play --scenario examples/gate_matrix.jsonl --backend inject:/tmp/vpad.sock

# export a timed synthetic input timeline (Python 3 stdlib helper)
python3 scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl --check
```

Example output:

```text
[  0.000s] connect index=0
[  0.050s] update  index=0 buttons=0x0000 lt=0 rt=0 l=(0,0) r=(0,0)
[  0.100s] press   A -> buttons=0x1000
[  0.250s] release A -> buttons=0x0000
[  0.300s] disconnect index=0 (2 updates, 2 button edges)
```

## Scenario format

Scenarios are newline-delimited JSON objects. Lines starting with `#` and blank lines are ignored.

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

Supported operations: `connect`, `disconnect`, `press`, `release`, `button` (absolute), `trigger` (`LT`/`RT`, 0..255), `stick` (`left`/`right`, -1.0..1.0, up/right positive), `neutral`.

See [docs/scenario-format.md](docs/scenario-format.md) and [`config/scenario.schema.json`](config/scenario.schema.json).
Ready-to-run examples: `examples/press_a.jsonl` (minimal), `examples/demo.jsonl`
(tour), `examples/synthetic_gates.jsonl` (full synthetic input sweep), and
`examples/gate_matrix.jsonl` (deterministic per-gate injection matrix).

## Wire JSON

The `jsonl`, `udp` and `inject` backends emit the same compact XInput-style JSON used by several remote-play control channels:

```json
{"action":"gpd_connect","index":0}
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":0,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
{"action":"gpd_disconnect","index":0}
```

Trigger values are `0..255`; stick axes are `-32768..32767`. Button bits follow the XInput layout. The schema is documented in [docs/protocol.md](docs/protocol.md).

## Project layout

```text
.
├── .github/workflows/ci.yml     # build + test on macOS/Linux
├── ARCHITECTURE.md              # repo layout, invariants, backend + security rules
├── CONTRIBUTING.md
├── config/scenario.schema.json  # machine-readable scenario schema
├── docs/                        # architecture, backends, protocol, scenario spec
├── examples/                    # ready-to-run scenarios
├── include/vpad/                # public C headers
├── scripts/                     # helper scripts (check.sh, check-examples.sh, timeline_replay.py)
├── src/
│   ├── core/                    # gamepad state machine + scenario loader
│   ├── backends/                # dump, jsonl, udp, inject, iohid, null, registry
│   └── cli/                     # vpad command-line tool
├── tests/                       # dependency-free C test suite
├── CONTRIBUTING.md
├── Makefile
└── LICENSE
```

## Native HID backend (`iohid`)

```sh
./build/vpad play --scenario examples/demo.jsonl --backend iohid
```

This backend creates an `IOHIDUserDevice` gamepad with 16 buttons and six 8-bit axes/triggers. On modern macOS, creating a userspace HID device typically requires Input Monitoring permission and may be blocked by TCC, hardened runtime, or the absence of a DriverKit/AMFI entitlement. `vpad` will report the failure clearly; the other backends remain fully functional. See [docs/backends.md](docs/backends.md) for troubleshooting and the roadmap for a DriverKit backend.

## Development

```sh
make            # build build/vpad
make test       # build and run the unit tests
make clean      # remove build artifacts
make install    # install to /usr/local (override PREFIX=...)
```

Formatting: C sources follow the style in `.editorconfig` (4 spaces, 100-column soft limit). No formatter is required.

## License

MIT — see [LICENSE](LICENSE).
