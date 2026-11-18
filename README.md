# vpad — Virtual Gamepad Lab for macOS and Linux

`vpad` is a small, dependency-free C toolkit and command-line utility for **defining, validating, replaying, and exporting synthetic gamepad input** on macOS and Linux. It is designed to be useful anywhere you need deterministic controller input without a physical gamepad:

- automated tests for games, emulators, remote-play clients, and input bridges
- reproducible bug reports ("press A at t=0.2s, hold LT at 40% for 500ms")
- a single scenario file that can be rendered as human-readable traces, XInput-style JSON, UDP datagrams, or a macOS HID device

> Status: early-stage / experimental. The core state machine, scenario player, and dump/JSONL/UDP/UNIX-socket backends are functional and covered by tests. On stock macOS the `ojd` backend publishes a real virtual Xbox-style gamepad through a running [OpenJoystickDriver](https://openjoystickdriver.net) app (no SIP/AMFI changes, no reboot). The direct `iohid` backend is experimental and gated by Apple's restricted `com.apple.developer.hid.virtual.device` entitlement (see [docs/backends.md](docs/backends.md)).

## Positioning

`vpad` is a deterministic synthetic controller-input lab and transport adapter:
it takes one portable JSONL scenario and replays it reproducibly through traces,
wire protocols, sockets, or a real virtual Xbox-style gamepad via
OpenJoystickDriver on macOS.

- **What it is for:** reproducing controller bugs without physical hardware;
  protocol and regression tests for remote-play clients and input bridges;
  driving a real macOS virtual gamepad through the normal `GCController` path to
  verify an application or remote-play chain end to end; and rewriting test
  scenarios between logical layouts with `--remap` / `vpad remap`.
- **What it is not:** a physical HID driver, a physical controller remapper, a
  remote-play client, or an app patcher. Physical layout mapping belongs in the
  input layer (for example an OpenJoystickDriver profile); `vpad` verifies the
  resulting behavior deterministically. It never stores tokens, device IDs,
  private paths, or vendor binaries in the repository.

See [docs/verification.md](docs/verification.md) for a layered verification
playbook that uses the same scenario at every stage.

## Why this exists

Debugging controller input through remote-play software is painful: input is invisible, timing-sensitive, and tied to physical hardware. `vpad` separates the problem into two reusable pieces:

1. a **portable virtual gamepad model** (buttons, triggers, sticks, XInput-style bitmasks and JSON)
2. **scenario playback** with a pluggable backend (trace, JSONL, UDP, native HID)

The same scenario can drive a dry-run trace in CI, a UDP test harness on another machine, a UNIX-socket injector, or a real macOS virtual gamepad visible to GameController and remote-play clients.

## Features

- Zero third-party dependencies; plain C99 and POSIX.
- Architecture and contribution rules live in [ARCHITECTURE.md](ARCHITECTURE.md) and
  [CONTRIBUTING.md](CONTRIBUTING.md). Read them before changing code.
- Xbox-style layout: A/B/X/Y, bumpers, triggers, sticks, D-pad, Back/Start/Guide/L3/R3.
- XInput-compatible button bitmask (`A=0x1000`, `B=0x2000`, `X=0x4000`, `Y=0x8000`, …).
- JSONL scenario format with timestamps and validation.
- Simultaneous one-to-one control remapping via `--remap SPEC` or `--remap-file PATH` on `validate`, `play`, `demo`, and `remap` (e.g. `A=B,B=A,LT=RT,RT=LT`), plus `vpad remap` to write canonical mapped JSONL; see [docs/remapping.md](docs/remapping.md).
- Real-time pacing (`--realtime`, `--speed F`) and repeat playback (`--repeat N`, or `--loop` until Ctrl-C with clean backend shutdown) for sustained manual or automated verification.
- Backends:
  - `dump` — human-readable trace
  - `jsonl` — newline-delimited protocol JSON (`gpd_connect` / `gpd_update` / `gpd_disconnect`)
  - `udp` — send the same JSON datagrams to a host/port
  - `inject` — send the same JSON lines to a UNIX stream socket (local scenario injection)
  - `ojd` — on macOS, publish a real virtual Xbox-style gamepad through a running OpenJoystickDriver endpoint (no vpad entitlement; token via `VPAD_OJD_TOKEN`)
  - `iohid` — experimental direct `IOHIDUserDevice` virtual gamepad (macOS; requires restricted Apple entitlement, fails closed otherwise)
  - `null` — no-op sink
- Built-in assertion snapshots: `vpad expect --scenario PATH --expected WIRE.jsonl [--update]` compares the deterministic `jsonl` backend output line by line, reports the first mismatch, and exits non-zero for CI.
- Built-in `demo`, `validate`, `remap`, `expect`, `play`, `backends`, and `doctor` commands.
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

# built-in demo scenario (same trace shape as below)
./build/vpad demo --backend dump --quiet

# emit protocol JSON lines
./build/vpad play --scenario examples/press_a.jsonl --backend jsonl

# emit JSON lines with a simultaneous A/B + trigger swap
./build/vpad play --scenario examples/press_a.jsonl --backend jsonl \
  --remap 'A=B,B=A,LT=RT,RT=LT'

# assert deterministic wire output against a golden snapshot
./build/vpad expect --scenario examples/gate_matrix.jsonl \
  --expected tests/golden/gate_matrix.wire.jsonl

# refresh a golden snapshot after an intentional change
./build/vpad expect --scenario examples/press_a.jsonl \
  --expected path/to/press_a.wire.jsonl --update

# apply the bundled Switch-style layout swap from a remap file
./build/vpad play --scenario examples/demo.jsonl --backend dump \
  --remap-file examples/switch_layout.remap

# write a canonical remapped scenario for another tool
./build/vpad remap --scenario examples/demo.jsonl \
  --remap-file examples/switch_layout.remap --output demo_remapped.jsonl

# play in real time
./build/vpad play --scenario examples/demo.jsonl --backend dump --realtime

# repeat a scenario three times (timestamps continue across passes)
./build/vpad play --scenario examples/press_a.jsonl --backend dump --repeat 3

# send to a local UDP listener
./build/vpad play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876

# inject wire JSON lines into a local UNIX stream socket listener
./build/vpad play --scenario examples/gate_matrix.jsonl --backend inject:/tmp/vpad.sock

# publish a real macOS virtual Xbox-style gamepad (requires OpenJoystickDriver; see below)
export VPAD_OJD_TOKEN='ojd_...'   # from: ojd access grant --token vpad --scope control
./build/vpad play --scenario examples/demo.jsonl --backend ojd --realtime

# keep cycling the full gate matrix through the virtual gamepad until Ctrl-C
./build/vpad play --scenario examples/gate_matrix.jsonl --backend ojd --realtime --loop

# export a timed synthetic input timeline (Python 3 stdlib helper)
python3 scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl --check
```

Example output of `vpad demo --backend dump --quiet` (stdout; with `--quiet` the
stderr summary is suppressed):

```text
[  0.000s] connect index=0
[  0.050s] update  index=0 buttons=0x0000 lt=0 rt=0 l=(0,0) r=(0,0)
[  0.100s] update  index=0 buttons=0x1000 lt=0 rt=0 l=(0,0) r=(0,0)
[  0.250s] update  index=0 buttons=0x0000 lt=0 rt=0 l=(0,0) r=(0,0)
[  0.300s] update  index=0 buttons=0x0000 lt=128 rt=0 l=(0,0) r=(0,0)
[  0.400s] update  index=0 buttons=0x0000 lt=128 rt=0 l=(24575,-8192) r=(0,0)
[  0.500s] update  index=0 buttons=0x0000 lt=0 rt=0 l=(0,0) r=(0,0)
[  0.600s] disconnect index=0 (6 updates, 2 button edges)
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
`examples/switch_layout.remap` is a sample remap file for `--remap-file`.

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
├── docs/                        # architecture, backends, protocol, scenario spec, remapping, verification
├── examples/                    # ready-to-run scenarios and switch_layout.remap
├── include/vpad/                # public C headers
├── scripts/                     # helper scripts (check.sh, check-examples.sh, timeline_replay.py)
├── src/
│   ├── core/                    # gamepad state machine + scenario loader/remap
│   ├── backends/                # dump, jsonl, udp, inject, ojd, iohid, null, registry
│   └── cli/                     # vpad command-line tool
├── tests/                       # C tests + CLI remap/playback/expect tests + golden/
├── Makefile
└── LICENSE
```

## Virtual gamepad backend (`ojd`)

On macOS, `vpad` can publish a real virtual gamepad (`045E:0B13`, exposed by
the OS as `Xbox Wireless Controller` and to GameController as
`GCXboxGamepad`) through [OpenJoystickDriver](https://openjoystickdriver.net)
(OJD), a signed app that holds Apple's restricted virtual-HID entitlement.
`vpad` itself needs no entitlement and does not modify SIP, AMFI, system
extensions, or installed apps.

One-time setup (see [docs/backends.md](docs/backends.md) for details):

1. Install and launch OpenJoystickDriver 0.8.0+ and grant it **Input
   Monitoring** and **Accessibility** in System Settings.
2. Enable OJD's local endpoint and create a control token:
   `ojd access enable` then `ojd access grant --token vpad --scope control`.
3. Export the token printed by the grant: `export VPAD_OJD_TOKEN='ojd_...'`.
   Never commit the token or put it in scripts/logs.

```sh
./build/vpad play --scenario examples/demo.jsonl --backend ojd --realtime
./build/vpad play --scenario examples/demo.jsonl --backend ojd:generic --realtime
```

Supported profile suffixes: `game-controller-compatible` (default),
`generic`, `sdl-compatible`, `in-control-compatible`, `dual-sense-compatible`.
The backend keeps the feed alive across long scenario pauses with protocol
keepalives and removes the virtual gamepad on `disconnect` or exit.
`tests/test_ojd_backend.py` verifies the protocol against a fake endpoint, so
`make test` does not need OJD installed.

## Direct HID backend (`iohid`)

```sh
./build/vpad play --scenario examples/demo.jsonl --backend iohid
```

This experimental backend calls `IOHIDUserDeviceCreateWithProperties` directly
with a 16-button, six-axis report descriptor. On stock macOS it fails closed:
the kernel requires the restricted `com.apple.developer.hid.virtual.device`
entitlement from a provisioning profile. Input Monitoring/Accessibility alone
do not grant it, and ad-hoc signing with the entitlement is rejected by AMFI at
launch. The backend reports this clearly and exits non-zero. It never attempts
to bypass TCC, AMFI or SIP. See [docs/backends.md](docs/backends.md) for details.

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
