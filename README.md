# padrig - Virtual Gamepad Lab for macOS, Linux and Windows

padrig is a small, dependency-free C toolkit and command-line tool for
defining, validating, replaying, and exporting synthetic gamepad input on
macOS, Linux, and Windows. A JSONL scenario describes the input sequence;
padrig replays it as a readable trace, XInput-style JSON, UDP or UNIX-socket
messages, or a real virtual gamepad on macOS and Windows.

Typical uses include automated tests for games and emulators, protocol
regression tests for remote-play clients and input bridges, reproducible bug
reports such as pressing A at 0.2s while holding LT at 40% for 500ms, and
end-to-end checks of a virtual device path in CI or on a developer's desk.

> Status: early-stage and evolving. The state machine, scenario player, core
> backends, snapshot assertions, and C/Python/Node interfaces are covered by
> tests. The macOS ojd backend publishes a real virtual gamepad through a
> running [OpenJoystickDriver](https://openjoystickdriver.net) app; the Windows
> vigem backend publishes one through the ViGEmBus driver. The direct
> iohid backend is experimental and requires Apple's restricted virtual HID
> entitlement; see [docs/backends.md](docs/backends.md).

## Scope

padrig is a deterministic synthetic controller-input lab and transport
adapter. One portable JSONL scenario can be checked as a dry-run trace, fed to a
wire protocol or socket, or replayed through a real virtual gamepad on macOS
(`GCController` apps) or Windows (XInput) for remote-play testing. See
[docs/library.md](docs/library.md) for the testing view and
[docs/verification.md](docs/verification.md) for the layered verification
process.

## Install

On macOS with Homebrew:

```sh
brew tap xtr-hub/padrig
brew install padrig
```

Homebrew installs the CLI, static library, headers, and `padrig.pc`. For a
manual build, you need a C99 compiler and `make` on macOS or Linux, or an
MSYS2/MinGW-w64 toolchain on Windows; see [docs/windows.md](docs/windows.md).

## Quick start

You need a C99 compiler and `make` (MSYS2/MinGW on Windows).

```sh
make
make test

# list backends and run local diagnostics
./build/padrig backends
./build/padrig doctor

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

# on Windows, publish a real virtual Xbox 360 pad (requires the ViGEmBus driver)
./build/padrig play --scenario examples/demo.jsonl --backend vigem --realtime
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
- `padrig expect --scenario ... --expected ...` captures the canonical JSONL
  wire output in memory and compares it line by line with a checked-in golden
  file. On a mismatch it prints the first differing line with expected and
  actual values and exits 1; usage errors exit 2. `--update` rewrites the
  golden file, and `--remap` / `--remap-file` work with snapshots too.
  `--quiet` hides the success line; failure details still print.
- `padrig play --backend jsonl --quiet` gives you a clean machine-readable stream
  on stdout. `--repeat N` runs the whole scenario N times and `--loop` keeps
  going until `SIGINT`/`SIGTERM`, closing the backend cleanly. Repeated passes
  continue timestamps from the previous pass so dump output stays monotonic.
  `--loop` requires a scenario spanning at least a microsecond.
- `padrig remap` writes the mapped scenario itself, which is handy when another
  tool needs a fixed scenario variant.

`examples/gate_matrix.jsonl` is the broad smoke scenario. It presses every
mapped button including all four D-pad directions, moves both triggers, and
sweeps both sticks through all four directions. Its golden output lives in
`tests/golden/gate_matrix.wire.jsonl`. `examples/press_a.jsonl` is the minimal
example, and `examples/switch_layout.remap` is a sample mapping file.

## Using padrig from code

You can also call padrig directly from test code. The repository ships a small
C library plus dependency-free Python and Node.js bindings; see
[docs/library.md](docs/library.md) for the full guide.

```sh
# C library and headers
make install PREFIX="$HOME/.local"
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig:$PKG_CONFIG_PATH"
cc -std=c99 test.c $(pkg-config --cflags padrig) $(pkg-config --libs padrig) -o test

# Python binding (build the CLI first, then point PADRIG_BIN at it or put it on PATH)
pip install padrig

# Node.js / TypeScript binding
npm install padrig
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

Both bindings are thin subprocess wrappers that return captured stdout, stderr,
and exit status, and raise a typed error on failure. The C install tree includes
`libpadrig.a`, public headers, and `padrig.pc` for `pkg-config` and package
maintainers.

## macOS virtual gamepad with ojd

On macOS, padrig publishes a real virtual gamepad with USB ID 045E:0B13.
macOS shows it as Xbox Wireless Controller, and GameController reports it as
`GCXboxGamepad`. It goes through the signed
[OJD](https://openjoystickdriver.net) app, which holds Apple's restricted
virtual-HID entitlement.

One-time setup; details are in [docs/backends.md](docs/backends.md):

1. Install and launch OpenJoystickDriver 0.8.0 and grant it Input Monitoring
   and Accessibility in System Settings. See [docs/backends.md](docs/backends.md).
2. Enable the endpoint and create a control token:
   `ojd access enable` then `ojd access grant --token padrig --scope control`.
3. Export the token printed by the grant: `export PADRIG_OJD_TOKEN='ojd_...'`,
   or save it in a 0600 file and export `PADRIG_OJD_TOKEN_FILE` pointing at it.
   Keep tokens out of commits, logs, and reports.

```sh
./build/padrig play --scenario examples/demo.jsonl --backend ojd --realtime
./build/padrig play --scenario examples/demo.jsonl --backend ojd:generic --realtime
```

The default profile is `game-controller-compatible`. Other supported suffixes
are `generic`, `sdl-compatible`, `in-control-compatible`, and
`dual-sense-compatible`. The backend keeps the feed alive across long pauses
with protocol keepalives and removes the virtual gamepad on `disconnect`, exit,
or an interrupt of `--loop`. `tests/test_ojd_backend.py` talks to a fake
endpoint.

## Windows virtual gamepad with vigem

On Windows, padrig publishes a real virtual Xbox 360 Controller (USB
045E:028E) through the [ViGEmBus driver](https://github.com/nefarius/ViGEmBus/releases).
It talks to the bus directly, without ViGEmClient.dll. Install ViGEmBus once
with administrator rights, then:

```sh
./build/padrig doctor    # reports "vigem bus       : ViGEmBus ready"
./build/padrig play --scenario examples/demo.jsonl --backend vigem --realtime
```

When ViGEmBus is missing, `padrig play --backend vigem` prints the ViGEmBus
releases URL and `padrig doctor` reports `vigem bus       : NOT READY` with the
same install hint. The pad appears in XInput slots and games; `disconnect`,
exit, or Ctrl-C of `--loop` unplugs it. Build and setup notes are in
[docs/windows.md](docs/windows.md), backend details in
[docs/backends.md](docs/backends.md).

## Direct HID backend: iohid

```sh
./build/padrig play --scenario examples/demo.jsonl --backend iohid
```

This experimental backend calls `IOHIDUserDeviceCreateWithProperties` directly
with a 16-button, six-axis report descriptor. It needs the restricted
`com.apple.developer.hid.virtual.device` entitlement from a provisioning
profile. The entitlement is separate from Input Monitoring/Accessibility;
AMFI rejects ad-hoc signing at launch. The backend prints the missing-entitlement
diagnostic and exits non-zero. See [docs/backends.md](docs/backends.md).

## Platforms

macOS, Linux, and Windows share the scenario model, CLI, C library, and
bindings. On macOS, ojd communicates with OpenJoystickDriver; on Windows,
vigem talks to the ViGEmBus driver. On Linux, padrig runs as an unprivileged
userspace process. jsonl, udp, inject, dump, and null work everywhere. Build,
install, permission, and host-adapter notes are in
[docs/linux.md](docs/linux.md) and [docs/windows.md](docs/windows.md).

## Security notes

- Supply OJD tokens through `PADRIG_OJD_TOKEN` or a 0600 `PADRIG_OJD_TOKEN_FILE`.
- The Python and Node bindings invoke the CLI with argument arrays. In CI, set
  `PADRIG_BIN` to the absolute path of the built executable to avoid `PATH`
  shadowing.
- The udp and inject backends send data to the destination you specify. Send
  only to local test harnesses or trusted hosts; see
  [docs/security.md](docs/security.md) for the trust model and packaging notes.

## Scenario format

Scenarios are newline-delimited JSON objects. Blank lines and lines whose first
non-space character is `#` are ignored.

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

Supported operations are `connect`, `disconnect`, `press`, `release`, `button`,
`trigger`, `stick`, and `neutral`. `button` sets an absolute state. `trigger`
takes `LT` or `RT` with values 0 to 255. `stick` takes `left` or `right` with
axes in -1.0 to 1.0, where up and right are positive. See
[docs/scenario-format.md](docs/scenario-format.md) and
[`config/scenario.schema.json`](config/scenario.schema.json).

Ready-to-run examples live in `examples/`:

- `press_a.jsonl`: minimal press/release, trigger, and stick
- `demo.jsonl`: 12-event tour; built-in `padrig demo` is shorter
- `synthetic_gates.jsonl`: trigger and stick sweep
- `gate_matrix.jsonl`: every canonical button, both triggers, and both sticks
  in all four directions
- `walk_and_jump.jsonl`: small gameplay-like sequence
- `switch_layout.remap`: sample remap file for `--remap-file`

## Wire JSON and backends

The jsonl, udp, and inject backends emit the same compact XInput-style
JSON used by several remote-play control channels:

```json
{"action":"gpd_connect","index":0}
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":0,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
{"action":"gpd_disconnect","index":0}
```

Trigger values are 0 to 255 and stick axes are -32768 to 32767. Button bits
follow the XInput layout. The field order is part of the contract. See
[docs/protocol.md](docs/protocol.md) and
[docs/integrations/remote-play-json.md](docs/integrations/remote-play-json.md).

| Backend | What it does |
|---|---|
| `null` | discard everything; handy for timing or validation tests |
| `dump` | human-readable trace to stdout or a file |
| `jsonl` | one wire JSON object per line; deterministic golden format for `expect` |
| `udp` | same wire JSON as UDP datagrams to `udp:host:port`; supports `[ipv6]:port` |
| `inject` | same wire JSON lines to a UNIX stream socket `inject:/path` |
| `ojd` | macOS: publish a real virtual Xbox-style gamepad via OpenJoystickDriver |
| `vigem` | Windows: publish a real virtual Xbox 360 pad via the ViGEmBus driver |
| `iohid` | experimental direct `IOHIDUserDevice` backend; requires Apple's restricted entitlement |

## Documentation map

- [docs/verification.md](docs/verification.md): layered checks from scenario and
  wire assertions to a real virtual gamepad and a remote-play host.
- [docs/library.md](docs/library.md): C library, Python and Node bindings, other
  languages, and install or packaging details.
- [docs/linux.md](docs/linux.md): Linux support, permissions, and CI notes.
- [docs/windows.md](docs/windows.md): Windows support, MSYS2/MinGW builds, and
  vigem setup.
- [docs/security.md](docs/security.md): tokens, subprocess rules, network
  backends, and trust boundaries.
- [docs/remapping.md](docs/remapping.md): `--remap`, `--remap-file`, and
  `padrig remap`.
- [docs/scenario-format.md](docs/scenario-format.md) and
  [docs/protocol.md](docs/protocol.md): the two stable formats.
- [docs/backends.md](docs/backends.md): every backend and OJD setup.
- [docs/synthetic-replay.md](docs/synthetic-replay.md): the optional Python
  timeline helper for FIFO and process integrations.

## Development

```sh
make               # build CLI, libpadrig.a, padrig.pc
make test          # C, CLI, fake OJD, and binding tests when runtimes exist
make test-install  # install into a temp prefix and compile examples/embed_c.c
make test-packages # build and install the pip/npm package tarballs
make clean
make install       # PREFIX=... (DESTDIR supported)
```

## License

MIT. See [LICENSE](LICENSE).
