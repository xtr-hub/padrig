# Backends

Backends are selected with `--backend SPEC`. `padrig backends` prints the registry.

| Backend | Spec | Output | Notes |
|---------|------|--------|-------|
| `null` | `null` | none | no-op sink; rejects any argument |
| `dump` | `dump` or `dump:/path` | text trace | stdout by default; `-` also means stdout |
| `jsonl` | `jsonl` or `jsonl:/path` | wire JSON lines | stdout by default; `-` also means stdout |
| `udp` | `udp:host:port` or `udp:[ipv6]:port` | wire JSON datagrams | resolves host with `getaddrinfo`; connects a UDP socket |
| `inject` | `inject:/path`, alias `inject:unix:/path` | wire JSON lines | connects an `AF_UNIX` `SOCK_STREAM` socket; writes `\n`-terminated objects |
| `ojd` | `ojd[:profile]` | macOS/Linux virtual gamepad | talks to a running OpenJoystickDriver-compatible endpoint; on macOS publishes a real `IOHIDResource`/GameController device |
| `vigem` | `vigem` | Windows virtual gamepad | virtual Xbox 360 pad through the ViGEmBus driver; fails at open on other platforms |
| `iohid` | `iohid` | HID input reports | experimental direct `IOHIDUserDevice`; requires the restricted `com.apple.developer.hid.virtual.device` entitlement; fails at open otherwise |

## Failure behaviour

All backends are opened before playback starts. Open failures return a
human-readable, lower-case error on stderr. For example, inject reports a
missing socket as `inject: cannot connect to UNIX socket "/tmp/x.sock": No such
file or directory`. Runtime callback failures print a diagnostic to stderr and
stop the CLI with a non-zero exit code.

## inject: UNIX socket injection

inject connects to a local `AF_UNIX`/`SOCK_STREAM` socket and writes each
connect/update/disconnect event as one wire JSON line. The peer is usually a
probe harness or test double that reads those lines; the backend only connects
to an already-bound socket.

```sh
# with an AF_UNIX SOCK_STREAM listener already reading lines on /tmp/padrig.sock
./build/padrig play --scenario examples/gate_matrix.jsonl --backend inject:/tmp/padrig.sock
```

Constraints: the path must fit in `sockaddr_un.sun_path`, which allows 103
bytes on macOS and 107 on Linux and Windows (Winsock `AF_UNIX`, Windows 10
1803 or later). The listener must already be bound and listening, and
writes are synchronous and blocking, so the peer should read promptly.

## udp

```sh
./build/padrig play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876
```

One JSON object per datagram. Hostname resolution happens at open; a bad host,
missing port or socket error produces an error at open.

## ojd: virtual gamepad via OpenJoystickDriver

ojd sends frames to [OpenJoystickDriver](https://openjoystickdriver.net), or
OJD. OJD is a signed and notarized third-party app that holds
`com.apple.developer.hid.virtual.device`. OJD creates the `IOHIDUserDevice`, and
macOS publishes it to GameController and HID clients as a virtual Xbox-style
gamepad. padrig talks to OJD's local endpoint socket.

### Prerequisites

1. Install and launch OpenJoystickDriver 0.8.0. `ojd service start` starts it in
   the background. The endpoint API used here is `openjoystickdriver/v1alpha6`.
2. Grant OJD Input Monitoring and Accessibility in System Settings. Restart OJD
   if its Access screen asks.
3. Enable the local endpoint and create a control token. Run the grant
   interactively, or add `--force` in a script to skip confirmation prompts:

   ```sh
   ojd access enable
   ojd access grant --token padrig --scope control
   ```

   The grant prints the token once. Export it in the environment that runs
   padrig:

   ```sh
   export PADRIG_OJD_TOKEN='ojd_...'   # value printed by ojd access grant
   ```

   Alternatively, save the token in a file only your user can read and point
   padrig at it:

   ```sh
   printf '%s\n' 'ojd_...' > "$HOME/ojd-token"   # value printed by the grant
   chmod 600 "$HOME/ojd-token"
   export PADRIG_OJD_TOKEN_FILE="$HOME/ojd-token"
   ```

   The file must be a regular file owned by you with no group or other access
   (mode 0600). padrig trims trailing whitespace and wipes the buffer after
   hashing. `PADRIG_OJD_TOKEN` wins when both are set.

The endpoint socket defaults to `"$TMPDIR/com.openjoystickdriver.endpoint.sock"`.
When `TMPDIR` is unset it uses
`/tmp/com.openjoystickdriver.endpoint.sock`. Environment variables:

| Variable | Required | Meaning |
|----------|----------|---------|
| `PADRIG_OJD_TOKEN` | one of the two | token from `ojd access grant --token ... --scope control` |
| `PADRIG_OJD_TOKEN_FILE` | one of the two | path to a 0600 file holding the token; used when `PADRIG_OJD_TOKEN` is unset |
| `PADRIG_OJD_TOKEN_NAME` | no | token name; defaults to `padrig` and must match the grant |
| `PADRIG_OJD_SOCKET` | no | explicit endpoint socket path; overrides `$TMPDIR/...` |

At open, padrig hashes the token with SHA-256 and uses that digest as the
HMAC-SHA256 key for the endpoint's nonce challenge. `padrig doctor` checks
whether the endpoint socket answers and reports which token source is
configured, without printing the token.

### Profiles

ojd defaults to `game-controller-compatible`. The spec suffix selects an OJD
virtual gamepad profile; both the CLI name and the raw profile ID are accepted:

| Spec suffix | OJD profile | Notes |
|-------------|-------------|-------|
| `generic` | `Generic` | generic HID gamepad |
| `sdl-compatible` | `SDLCompatible` | Xbox-style device for SDL games |
| `game-controller-compatible` | `GameControllerCompatible` | default; Xbox Wireless Controller and GCXboxGamepad |
| `in-control-compatible` | `InControlCompatible` | DualShock 4 compatible |
| `dual-sense-compatible` | `DualSenseCompatible` | DualSense compatible |

The default profile appears as Xbox Wireless Controller at 045E:0B13 over
Bluetooth HID, and as `GCXboxGamepad` in GameController.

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

- `connect` performs the endpoint handshake and sends `FeedRequest`. It returns
  once OJD replies `FeedSession`; by then the gamepad exists. A missing token or
  invalid profile fails at backend open. An unreachable socket or rejected token
  fails at `connect` with a diagnostic on stderr.
- Each state update sends one `Frame` line. padrig maps A, B, X, and Y to
  OJD `South`, `East`, `West`, and `North`. D-pad directions travel in the
  frame's `dpad` list as `DpadUp`, `DpadDown`, `DpadLeft`, and `DpadRight`;
  shoulders, stick clicks, Back/Start, and Guide use their OJD button names.
  Sticks are scaled to -1 to 1. padrig uses Y up while OJD frames use Y down,
  so Y is negated. Triggers are scaled 0 to 1.
- A background keepalive line is sent about every 500 ms, so OJD's 2-second
  idle timeout does not remove the gamepad during long pauses. Host
  `RumbleCommand` lines are read and ignored. If OJD ends the feed with a
  `Status` failure, playback stops and the server's code and message are
  printed.
- `disconnect`, or closing the backend, closes the endpoint connection. The
  virtual gamepad is removed immediately and all inputs are released. A later
  `connect` opens a fresh feed session. Interrupting `--loop` with Ctrl-C closes
  the backend through the same path.

The backend sends endpoint API version `openjoystickdriver/v1alpha6` frames
directly to the endpoint.

### Tests and limitations

- `tests/test_ojd_backend.py` is run by `make test` on Linux and macOS when
  `python3` exists (the backend is POSIX-only, so the test is skipped on Windows). It
  uses a fake endpoint in a temporary directory and covers the HMAC proof,
  profile request, frame mapping, keepalive across a 2.5 s pause, rejection
  diagnostics, token-file permissions, mid-feed `Status` failures, doctor's
  endpoint probe, and token non-leakage.
- On Linux the library and tests need C99 and pthreads; macOS also links IOKit
  and CoreFoundation for the iohid backend. macOS 10.12 (Sierra) or newer is
  required: playback pacing and ojd use `clock_gettime`, added in 10.12.

## vigem: virtual Xbox 360 pad on Windows

vigem publishes a real virtual Xbox 360 Controller (USB 045E:028E) through the
[ViGEmBus driver](https://github.com/nefarius/ViGEmBus/releases). It sends the
bus IOCTLs directly, without ViGEmClient.dll or another runtime. The pad shows
up in XInput slots, controller monitors, and games.

### Prerequisites

Install the ViGEmBus driver once with administrator rights. `padrig doctor`
reports `vigem bus       : ViGEmBus ready` when the bus answers. Without the
driver it reports `vigem bus       : NOT READY - ViGEmBus not found` with the
releases URL, and `play` fails at open with `vigem: ViGEmBus not found` and
the same link.

### Usage

```sh
./build/padrig play --scenario examples/demo.jsonl --backend vigem --realtime
./build/padrig play --scenario examples/gate_matrix.jsonl --backend vigem --realtime --repeat 3
./build/padrig play --scenario examples/gate_matrix.jsonl --backend vigem --realtime --loop
```

Playback semantics:

- `connect` plugs a target into the bus. The bus picks the XInput slot;
  padrig scans serial numbers until one plugs in, like the reference client.
  Another app's virtual pad simply occupies an earlier slot. It then waits for
  the device to become ready and submits the initial state.
- Each state update submits one full XUSB report. The wire state maps 1:1,
  Y up included, so no axis conversion happens here.
- The bus only accepts a report while xusb.sys has an interrupt read pending.
  Back-to-back updates briefly find none pending and the driver answers with
  win32 error 259; padrig waits for the next read and resubmits rather than
  drop a state. Other submit errors stop playback.
- `disconnect`, exit, or Ctrl-C of `--loop` unplugs the target and the pad
  disappears from XInput. Closing the bus handle also cleans up any target
  left plugged, so a crashed run does not leak a virtual pad.

### Tests and limitations

- Windows only; other platforms get `vigem backend is only available on
  Windows (ViGEmBus)` at open. The registry still lists it everywhere.
- CI compiles the backend but runners have no ViGEmBus driver, so real-device
  playback is verified manually: play a scenario and watch `XInputGetState`
  for the expected buttons, triggers, and stick values, then confirm the pad
  is gone after disconnect. See [verification.md](verification.md).

## iohid: experimental macOS backend

```sh
./build/padrig play --scenario examples/demo.jsonl --backend iohid
```

Creates a virtual gamepad directly with `IOHIDUserDeviceCreateWithProperties`
and sends 8-byte input reports via
`IOHIDUserDeviceHandleReportWithTimeStamp`. On a stock Mac this path requires Apple's restricted
`com.apple.developer.hid.virtual.device` entitlement from a provisioning
profile. Without it, `IOHIDUserDeviceCreateWithProperties` returns NULL and the
kernel reports `IOHIDResourceDeviceUserClient: ... is not entitled` and
`IOServiceOpen:0xe00002c2`, which means not permitted. AMFI rejects ad-hoc
signing with the entitlement at launch, using signal 9 or exit 137 with the
message "Code has restricted entitlements, but the validation of its code
signature failed".

The CLI prints the diagnostic and exits non-zero; elsewhere this backend
compiles as an unavailable stub. `disconnect` sends a neutral report, while
the virtual device stays enumerated until the backend closes.

## Adding a backend

Follow [ARCHITECTURE.md](../ARCHITECTURE.md): implement
`src/backends/backend_<name>.c`, declare only the internal constructor in
`include/padrig/backend.h`, register it in `src/backends/backend.c`, add it to
`LIB_SRCS` in the `Makefile`, cover it in `tests/test_padrig.c`, and document it
here plus in `README.md`.
