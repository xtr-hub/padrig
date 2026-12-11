# padrig — Virtual Gamepad Lab for macOS and Linux

`padrig` is a small, dependency-free C toolkit and command-line tool for
**defining, validating, replaying, and exporting synthetic gamepad input** on
macOS and Linux. Think of it as a scriptable controller: you describe what
should happen in a JSONL scenario, and `padrig` replays it as a readable trace,
XInput-style JSON, UDP or UNIX-socket messages, or a real virtual Xbox-style
gamepad on macOS.

It is meant for the places where physical controllers are inconvenient or
impossible: automated tests for games and emulators, protocol regression tests
for remote-play clients and input bridges, reproducible bug reports ("press A
at 0.2s, hold LT at 40% for 500ms"), and end-to-end checks of a virtual device
path in CI or on a developer's desk.

> Status: early-stage and evolving. The state machine, scenario player, core
> backends, snapshot assertions, and C/Python/Node interfaces are covered by
> tests. The macOS `ojd` backend publishes a real virtual gamepad through a
> running [OpenJoystickDriver](https://openjoystickdriver.net) app without SIP
> or AMFI changes. The direct `iohid` backend is experimental and gated by
> Apple's restricted virtual HID entitlement; see
> [docs/backends.md](docs/backends.md).

## What padrig is — and what it isn't

`padrig` is a **deterministic synthetic controller-input lab** and transport
adapter. One portable JSONL scenario can be checked as a dry-run trace, fed to a
wire protocol or socket, or replayed through a real macOS virtual Xbox-style
gamepad for `GCController` apps and remote-play testing.

It is deliberately *not* a physical HID driver, a controller remapper, a
remote-play client, or an app patcher. Physical layout mapping belongs in the
input layer (for example an OpenJoystickDriver profile); `padrig` gives you a
repeatable way to verify what happens before and after that layer. It does not
claim physical controllers, elevate privileges, or patch third-party
applications. If that boundary is clear, the tool stays small and predictable;
see [docs/library.md](docs/library.md) for the testing-focused view and
[docs/verification.md](docs/verification.md) for a layered verification
playbook.

## Quick start

You need a C99 compiler and `make` on macOS or Linux.

```sh
make
make test

# list backends
./build/padrig backends

# validate a scenario
./build/padrig validate --scenario examples/press_a.jsonl

# inspect a dry-run trace (no timing delay)
./build/padrig play --scenario examples/press_a.jsonl --backend dump

# built-in demo scenario
./build/padrig demo --backend dump --quiet

# emit protocol JSON lines
./build/padrig play --scenario examples/press_a.jsonl --backend jsonl

# emit JSON lines with a simultaneous A/B + trigger swap
./build/padrig play --scenario examples/press_a.jsonl --backend jsonl \
  --remap 'A=B,B=A,LT=RT,RT=LT'

# assert deterministic wire output against a golden snapshot
./build/padrig expect --scenario examples/gate_matrix.jsonl \
  --expected tests/golden/gate_matrix.wire.jsonl

# refresh a golden snapshot after an intentional change
./build/padrig expect --scenario examples/press_a.jsonl \
  --expected path/to/press_a.wire.jsonl --update

# apply the bundled Switch-style layout swap from a remap file
./build/padrig play --scenario examples/demo.jsonl --backend dump \
  --remap-file examples/switch_layout.remap

# write a canonical remapped scenario for another tool
./build/padrig remap --scenario examples/demo.jsonl \
  --remap-file examples/switch_layout.remap --output demo_remapped.jsonl

# play in real time, or repeat a few times (timestamps continue across passes)
./build/padrig play --scenario examples/demo.jsonl --backend dump --realtime
./build/padrig play --scenario examples/press_a.jsonl --backend dump --repeat 3

# send to a local UDP listener or inject into a UNIX stream socket
./build/padrig play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876
./build/padrig play --scenario examples/gate_matrix.jsonl --backend inject:/tmp/padrig.sock

# publish a real macOS virtual Xbox-style gamepad (requires OpenJoystickDriver)
export PADRIG_OJD_TOKEN='ojd_...'   # from: ojd access grant --token padrig --scope control
./build/padrig play --scenario examples/demo.jsonl --backend ojd --realtime

# keep cycling the full gate matrix through the virtual gamepad until Ctrl-C
./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd --realtime --loop
```

`padrig demo --backend dump --quiet` prints:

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

## Automated testing with padrig

The CLI is designed to be easy to drive from a test runner or CI step:

- `padrig validate` checks a scenario before you run it.
- `padrig expect --scenario ... --expected ...` captures the canonical `jsonl`
  wire output in memory and compares it line by line with a checked-in golden
  file. On a mismatch it prints the first differing line (expected vs actual)
  and exits `1`; usage errors exit `2`. `--update` rewrites the golden file,
  and `--remap` / `--remap-file` work with snapshots too. `--quiet` hides the
  success line but never hides failure details.
- `padrig play --backend jsonl --quiet` gives you a clean machine-readable stream
  on stdout; `--repeat N` runs the whole scenario N times and `--loop` keeps
  going until `SIGINT`/`SIGTERM` (with a clean backend disconnect). Repeated
  passes continue timestamps from the previous pass so dump output stays
  monotonic; `--loop` requires a positive-duration scenario.
- `padrig remap` writes the mapped scenario itself, which is handy when another
  tool needs a fixed variant instead of a runtime mapping.

`examples/gate_matrix.jsonl` is the broad smoke scenario: it presses every
mapped button (including all four D-pad directions), moves both triggers, and
sweeps both sticks through all four directions. Its golden output lives in
`tests/golden/gate_matrix.wire.jsonl`. `examples/press_a.jsonl` is the minimal
example, and `examples/switch_layout.remap` is a sample mapping file.

## Using padrig from code

You do not have to write shell scripts around the CLI. The repository ships a
small C library plus dependency-free Python and Node.js bindings for test code.
See [docs/library.md](docs/library.md) for the full guide.

```sh
# C library and headers
make install PREFIX="$HOME/.local"
cc -std=c99 test.c $(pkg-config --cflags padrig) $(pkg-config --libs padrig) -o test

# Python binding (build the CLI first, then point PADRIG_BIN at it or put it on PATH)
pip install ./bindings/python

# Node.js / TypeScript binding
npm install ./bindings/node
```

```python
import padrig

padrig.validate("examples/press_a.jsonl")
padrig.expect("examples/gate_matrix.jsonl", "tests/golden/gate_matrix.wire.jsonl")

result = padrig.play(
    "examples/press_a.jsonl",
    backend="jsonl",
    remap="A=B,B=A",
    repeat=2,
)
assert '"buttons":8192' in result.stdout
```

```js
const padrig = require('padrig');

padrig.expect('examples/gate_matrix.jsonl', 'tests/golden/gate_matrix.wire.jsonl');
const out = padrig.play('examples/press_a.jsonl', { backend: 'jsonl', remap: 'A=B,B=A' });
console.log(out.stdout);
```

Both bindings are thin wrappers: they pass arguments directly to the CLI
(never through a shell), return captured stdout/stderr/exit status, and raise a
typed error on failure. That means every language that can start a process can
use `padrig` with the same behavior; the Python and Node packages simply make the
common test workflows pleasant. They contain no install scripts and no runtime
dependencies. The C install tree includes `libpadrig.a`, public headers, and a
`padrig.pc` file for `pkg-config` users and package maintainers.

## macOS virtual gamepad (`ojd`)

On macOS, `padrig` can publish a real virtual gamepad (`045E:0B13`, shown by the
OS as `Xbox Wireless Controller` and to GameController as `GCXboxGamepad`)
through [OpenJoystickDriver](https://openjoystickdriver.net) (OJD), a signed app
that holds Apple's restricted virtual-HID entitlement. `padrig` needs no
entitlement and does not modify SIP, AMFI, system extensions, or installed
apps.

One-time setup (details in [docs/backends.md](docs/backends.md)):

1. Install and launch OpenJoystickDriver 0.8.0+ and grant it **Input
   Monitoring** and **Accessibility** in System Settings.
2. Enable the endpoint and create a control token:
   `ojd access enable` then `ojd access grant --token padrig --scope control`.
3. Export the token printed by the grant: `export PADRIG_OJD_TOKEN='ojd_...'`.
   Never commit the token or paste it into logs or reports.

```sh
./build/padrig play --scenario examples/demo.jsonl --backend ojd --realtime
./build/padrig play --scenario examples/demo.jsonl --backend ojd:generic --realtime
```

Supported profile suffixes: `game-controller-compatible` (default), `generic`,
`sdl-compatible`, `in-control-compatible`, `dual-sense-compatible`. The backend
keeps the feed alive across long pauses with protocol keepalives and removes
the virtual gamepad on `disconnect`, exit, or an interrupt of `--loop`.
`tests/test_ojd_backend.py` talks to a fake endpoint, so `make test` does not
need OJD installed or a token.

## Direct HID backend (`iohid`)

```sh
./build/padrig play --scenario examples/demo.jsonl --backend iohid
```

This experimental backend calls `IOHIDUserDeviceCreateWithProperties` directly
with a 16-button, six-axis report descriptor. On stock macOS it fails closed:
the kernel requires the restricted `com.apple.developer.hid.virtual.device`
entitlement from a provisioning profile. Input Monitoring/Accessibility alone
do not grant it, and ad-hoc signing with the entitlement is rejected by AMFI at
launch. The backend reports this clearly and exits non-zero; it never attempts
to bypass TCC, AMFI, or SIP. See [docs/backends.md](docs/backends.md).

## Platforms: macOS and Linux

Both platforms get the same scenario model, CLI commands, C library, and
bindings. The difference is the real-device backend: on macOS, `ojd` can talk
to OpenJoystickDriver; on Linux, `padrig` stays a normal unprivileged process and
does not open `/dev/uinput` or load kernel modules. `jsonl`, `udp`, `inject`,
`dump`, and `null` work everywhere, which is usually what CI needs. For Linux
build/install notes, permissions, and how to plug it into a host-side adapter,
read [docs/linux.md](docs/linux.md).

## Security notes

- Tokens live only in environment variables such as `PADRIG_OJD_TOKEN`. They are
  never accepted as command-line arguments or written into scenarios,
  snapshots, or logs, and the command-line/driver diagnostics do not print them.
- `padrig` never asks for root, never edits third-party applications, and never
  bypasses OS entitlement or TCC checks.
- The Python and Node bindings invoke the CLI with argument arrays, not shell
  strings. In CI, set `PADRIG_BIN` to the absolute path of the executable you
  built; don't let a different `padrig` on `PATH` shadow it.
- `udp` and `inject` send data to a destination you choose. Keep them pointed
  at local test harnesses or trusted hosts; see [docs/security.md](docs/security.md)
  for the full trust model and packaging notes.

## Scenario format

Scenarios are newline-delimited JSON objects. Lines starting with `#` and blank
lines are ignored.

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

Supported operations: `connect`, `disconnect`, `press`, `release`, `button`
(absolute state), `trigger` (`LT`/`RT`, `0..255`), `stick`
(`left`/`right`, `-1.0..1.0`, up/right positive), and `neutral`. See
[docs/scenario-format.md](docs/scenario-format.md) and
[`config/scenario.schema.json`](config/scenario.schema.json).

Ready-to-run examples live in `examples/`: `press_a.jsonl` (minimal),
`demo.jsonl` (tour), `synthetic_gates.jsonl` (trigger/stick sweep),
`gate_matrix.jsonl` (all mapped buttons and directions), `walk_and_jump.jsonl`,
plus `switch_layout.remap` for `--remap-file`.

## Wire JSON and backends

The `jsonl`, `udp`, and `inject` backends emit the same compact XInput-style
JSON used by several remote-play control channels:

```json
{"action":"gpd_connect","index":0}
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":0,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
{"action":"gpd_disconnect","index":0}
```

Trigger values are `0..255`; stick axes are `-32768..32767`; button bits follow
the XInput layout. The field order is part of the contract. See
[docs/protocol.md](docs/protocol.md) and
[docs/integrations/remote-play-json.md](docs/integrations/remote-play-json.md).

| Backend | What it does |
|---|---|
| `null` | discard everything (useful for timing or validation tests) |
| `dump` | human-readable trace to stdout or a file |
| `jsonl` | one wire JSON object per line; deterministic golden format for `expect` |
| `udp` | same wire JSON as UDP datagrams to `udp:host:port` (supports `[ipv6]:port`) |
| `inject` | same wire JSON lines to a UNIX stream socket `inject:/path` |
| `ojd` | macOS: publish a real virtual Xbox-style gamepad via OpenJoystickDriver |
| `iohid` | experimental direct `IOHIDUserDevice` backend; requires Apple's restricted entitlement |

## Documentation map

- [docs/verification.md](docs/verification.md) — layered playbook from scenario
  and wire assertions to a real virtual gamepad and a remote-play host.
- [docs/library.md](docs/library.md) — C library, Python/Node bindings, other
  languages, install/packaging details.
- [docs/linux.md](docs/linux.md) — Linux support, permissions, CI notes.
- [docs/security.md](docs/security.md) — tokens, subprocess rules, network
  backends, and trust boundaries.
- [docs/remapping.md](docs/remapping.md) — `--remap`, `--remap-file`, and
  `padrig remap`.
- [docs/scenario-format.md](docs/scenario-format.md) and
  [docs/protocol.md](docs/protocol.md) — the two stable formats.
- [docs/backends.md](docs/backends.md) — every backend and OJD setup.
- [docs/synthetic-replay.md](docs/synthetic-replay.md) — the optional Python
  timeline helper for FIFO/process integrations.

## Development

```sh
make               # build build/padrig, build/libpadrig.a, build/padrig.pc
make test          # C tests, CLI tests, and binding tests when Python/Node exist
make test-install  # install into a temp prefix and compile an external C example
make test-packages # pip/npm package build + install smoke tests
make clean         # remove build artifacts
make install       # install CLI, static lib, headers, and pkg-config file
```

`make test` runs the C suite, CLI regression scripts, the fake-OJD protocol
test, and the Python/Node binding tests when those runtimes are available.
`make test-install` and `make test-packages` are the extra checks used by CI
and before cutting a release. Formatting is described in `.editorconfig`
(4 spaces, LF, roughly 100 columns; plain C99, no formatter required). Please
read [ARCHITECTURE.md](ARCHITECTURE.md) before changing module boundaries or
adding a backend; [CONTRIBUTING.md](CONTRIBUTING.md) has the short version.

```text
include/padrig/      public C headers (umbrella: padrig/padrig.h)
src/core/          state machine, scenario parser/formatter, remapping
src/backends/      dump/jsonl/udp/inject/ojd/iohid/null + registry
src/cli/           argument parsing, timing, orchestration
packaging/         pkg-config template
bindings/python/   Python package and tests (no runtime deps)
bindings/node/     Node.js package, TypeScript types, and tests (no runtime deps)
examples/          scenarios, remap example, and examples/embed_c.c
tests/             C unit tests, CLI shell tests, fake OJD endpoint, golden/
docs/              reference and human-facing guides
```

## About the name

`padrig` is short for "pad" + "test rig": a small bench where controller input
can be reproduced, asserted, and replayed. The name was checked against PyPI,
npm, Homebrew (formula and cask), crates.io, RubyGems, NuGet, and the AUR when
adopted and was unused in each; re-check before publishing new packages, since
registries change.

## License

MIT — see [LICENSE](LICENSE). Contributions are welcome; please keep changes
small, tested, and kind to the next person reading the diff.
