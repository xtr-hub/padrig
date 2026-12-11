# Backends

Backends are selected with `--backend SPEC`. `padrig backends` prints the registry.

| Backend | Spec | Output | Notes |
|---------|------|--------|-------|
| `null` | `null` | none | no-op sink; rejects any argument |
| `dump` | `dump` or `dump:/path` | text trace | stdout by default; `-` also means stdout |
| `jsonl` | `jsonl` or `jsonl:/path` | wire JSON lines | stdout by default; `-` also means stdout |
| `udp` | `udp:host:port` (or `udp:[ipv6]:port`) | wire JSON datagrams | resolves host with `getaddrinfo`; `connect()` on a UDP socket |
| `inject` | `inject:/path` (alias `inject:unix:/path`) | wire JSON lines | connects an `AF_UNIX` `SOCK_STREAM` socket; writes `\n`-terminated objects |
| `ojd` | `ojd[:profile]` | macOS virtual gamepad | talks to a running OpenJoystickDriver endpoint; real `IOHIDResource`/GameController device; no padrig entitlement needed |
| `iohid` | `iohid` | HID input reports | experimental direct `IOHIDUserDevice`; requires the restricted `com.apple.developer.hid.virtual.device` entitlement; fails closed otherwise |

## Failure behaviour

All backends are opened before playback starts. Open failures return a
human-readable, lower-case error via the CLI (for example `inject: cannot
connect to UNIX socket "/tmp/x.sock": No such file or directory`). Runtime
callback failures print a diagnostic to stderr and cause the CLI to stop with a
non-zero exit code; backends never call `exit()`.

## `inject` (UNIX socket injection)

`inject` is a small, dependency-free scenario-injection adapter for local test
harnesses: a listener creates an `AF_UNIX`/`SOCK_STREAM` socket, `padrig` connects
to it, and every connect/update/disconnect event is written as one wire JSON
line. The peer can be a probe harness running inside an injected process or any
test double.

```sh
# listener side (example): any AF_UNIX SOCK_STREAM listener that reads lines
./build/padrig play --scenario examples/gate_matrix.jsonl --backend inject:/tmp/padrig.sock
```

Constraints: the path must fit `sockaddr_un.sun_path` (103 bytes on macOS, 107
bytes on Linux), the listener must already be bound and listening, and the peer
must read promptly (writes are synchronous blocking writes). The backend never
bypasses OS sandboxing or permissions.

## `udp`

```sh
./build/padrig play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876
```

One JSON object per datagram. Hostname resolution happens at open; a bad host,
missing port or socket error produces an error at open.

## `ojd` (virtual gamepad via OpenJoystickDriver)

`ojd` publishes a real virtual Xbox-style gamepad on stock macOS without
changing SIP, AMFI, or kernel extensions, and without `padrig` holding any Apple
entitlement. It relies on [OpenJoystickDriver](https://openjoystickdriver.net)
(OJD), a signed and notarized third-party app that holds
`com.apple.developer.hid.virtual.device`. `padrig` only talks to OJD's local
endpoint socket; OJD creates the `IOHIDUserDevice` and macOS publishes it to
GameController and HID clients.

### Prerequisites

1. Install and launch OpenJoystickDriver 0.8.0 or newer (`ojd service start`
   starts it in the background).
2. Grant OJD **Input Monitoring** and **Accessibility** in System Settings and
   restart OJD if its Access screen asks. These TCC permissions belong to OJD,
   not to `padrig`.
3. Enable the local endpoint and create a control token (run interactively, or
   add `--force` for non-interactive setup):

   ```sh
   ojd access enable
   ojd access grant --token padrig --scope control
   ```

   The grant prints the token once. Keep it out of source control, shell
   history, logs, and reports; export it only in the environment that runs
   `padrig`:

   ```sh
   export PADRIG_OJD_TOKEN='ojd_...'   # value printed by ojd access grant
   ```

The endpoint socket defaults to
`"$TMPDIR/com.openjoystickdriver.endpoint.sock"` (or
`/tmp/com.openjoystickdriver.endpoint.sock` when `TMPDIR` is unset). Environment
variables:

| Variable | Required | Meaning |
|----------|----------|---------|
| `PADRIG_OJD_TOKEN` | yes | token from `ojd access grant --token ... --scope control` |
| `PADRIG_OJD_TOKEN_NAME` | no | token name; defaults to `padrig` (must match the grant) |
| `PADRIG_OJD_SOCKET` | no | explicit endpoint socket path; overrides `$TMPDIR/...` |

`padrig` never stores or prints the token. At open it hashes the token with
SHA-256 and uses that digest as the HMAC-SHA256 key for the endpoint's nonce
challenge.

### Profiles

`ojd` defaults to `game-controller-compatible`. The spec suffix selects an OJD
virtual gamepad profile; both the CLI name and the raw profile ID are accepted:

| Spec suffix | OJD profile | Notes |
|-------------|-------------|-------|
| `generic` | `Generic` | generic HID gamepad |
| `sdl-compatible` | `SDLCompatible` | Xbox-style device for SDL games |
| `game-controller-compatible` | `GameControllerCompatible` | **default**; appears as `Xbox Wireless Controller` (`045E:0B13`, Bluetooth HID) and as `GCXboxGamepad` in GameController |
| `in-control-compatible` | `InControlCompatible` | DualShock 4 compatible |
| `dual-sense-compatible` | `DualSenseCompatible` | DualSense compatible |

### Usage

```sh
# list backends (shows ojd)
./build/padrig backends

# real-time playback: press A, move sticks, pull RT, release, disconnect
./build/padrig play --scenario examples/demo.jsonl --backend ojd --realtime

# explicit profile
./build/padrig play --scenario examples/press_a.jsonl --backend ojd:generic --realtime

# sustained verification: repeat N times, or loop until Ctrl-C
./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd --realtime --repeat 3
./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd --realtime --loop
```

Playback semantics:

- `connect` performs the endpoint handshake, sends `FeedRequest`, and returns
  once OJD replies `FeedSession` (the gamepad exists at that point). A missing
  token or invalid profile fails at backend open; an unreachable socket or
  rejected token fails at `connect` with a diagnostic on stderr.
- Each state update sends one `Frame` line. `padrig` A/B/X/Y map to OJD
  `South`/`East`/`West`/`North`; D-pad, shoulders, sticks, Back/Start, Guide,
  L3/R3 use their OJD control names. Sticks are scaled to `-1..1` and Y is
  negated (padrig Y is up; OJD frame Y is down); triggers are scaled `0..1`.
- A background keepalive line is sent about every 500 ms, so OJD's 2-second
  idle timeout does not remove the gamepad during long scenario pauses.
  Host `RumbleCommand` lines are drained and ignored.
- `disconnect` (or closing the backend) closes the endpoint connection, which
  removes the virtual gamepad immediately and releases all inputs. A later
  `connect` opens a fresh feed session. Interrupting an active playback with
  Ctrl-C closes the backend through the same path, so the virtual gamepad is
  removed cleanly.

The backend uses endpoint API version `openjoystickdriver/v1alpha6` (OJD
0.8.0). OJD's own CLI startup is slow on some Intel Macs because it initializes
the full app catalog; using the endpoint directly avoids that per-run cost
(handshake to `FeedSession` was about 0.12 s in testing, versus 8-15 s for
`ojd virtual feed`).

### Tests and limitations

- `tests/test_ojd_backend.py` (run by `make test` when `python3` is available)
  starts a fake OJD endpoint in a temporary directory and verifies the HMAC
  challenge proof, `FeedRequest` profile, frame mapping, KeepAlive across a
  2.5 s idle gap, rejection diagnostics, and that no token leaks into output.
  It needs neither OJD nor any real virtual HID device.
- Runtime requirement: OJD is an external, optional app; `padrig` still builds
  and tests with only a C99 compiler and POSIX threads. The endpoint protocol
  may change in future OJD releases.
- This backend does not replace Apple's entitlement for projects that need to
  create their own HID device without OJD; it uses OJD's grant through OJD's
  supported automation API.

## `iohid` (experimental, macOS, entitlement-gated)

```sh
./build/padrig play --scenario examples/demo.jsonl --backend iohid
```

Creates a virtual gamepad directly with `IOHIDUserDeviceCreateWithProperties`
and sends 8-byte input reports via
`IOHIDUserDeviceHandleReportWithTimeStamp`. This path is **not usable on a
stock Mac without Apple's restricted entitlement**:

- Creating an `IOHIDUserDevice` requires
  `com.apple.developer.hid.virtual.device` from a provisioning profile. The
  SDK header says so explicitly.
- Without that entitlement, `IOHIDUserDeviceCreateWithProperties` returns NULL
  and the kernel log reports `IOHIDResourceDeviceUserClient: ... is not
  entitled` / `IOServiceOpen:0xe00002c2` (not permitted). Input Monitoring or
  Accessibility alone does not change this.
- Ad-hoc signing a binary with the entitlement does not work: AMFI rejects the
  restricted entitlement at launch (the process is killed with signal 9 /
  exit 137, "Code has restricted entitlements, but the validation of its code
  signature failed").
- Adding `CreateInactive` or using `IOHIDUserDeviceOptionsCreateOnActivate` does
  not bypass the entitlement check.

When creation fails, the backend returns the diagnostic and exits non-zero; it
never attempts to bypass TCC, AMFI or SIP. On non-Apple platforms it compiles as
an "unavailable" stub. For a working virtual gamepad on stock macOS use `ojd`.

## Adding a backend

Follow [ARCHITECTURE.md](../ARCHITECTURE.md) §4: implement
`src/backends/backend_<name>.c`, declare only the internal constructor in
`include/padrig/backend.h`, register it in `src/backends/backend.c`, add it to
`LIB_SRCS` in the `Makefile`, cover it in `tests/test_padrig.c`, and document it
here plus in `README.md`.
