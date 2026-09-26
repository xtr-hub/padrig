# Backends

A backend is selected with `--backend SPEC` and receives `connect`, `update`, and
`disconnect` callbacks. Unknown or malformed specs fail before playback starts.

| Spec | Description |
| --- | --- |
| `null` | Discards every event. Useful for benchmarks and parser tests. |
| `dump[:path]` | Human-readable trace. `path` defaults to stdout (`-` also means stdout). |
| `jsonl[:path]` | Compact protocol JSON, one object per line. Defaults to stdout. |
| `udp:host:port` | Sends each JSON object as one UDP datagram (newline-terminated) to an IPv4 host. |
| `iohid` | Experimental macOS `IOHIDUserDevice` virtual gamepad. |

## dump

```text
[  0.000s] connect    index=0
[  0.050s] update     index=0 buttons=0x0000 lt=0 rt=0 l=(0,0) r=(0,0)
[  0.150s] update     index=0 buttons=0x1000 lt=0 rt=0 l=(0,0) r=(0,0) changed=A+
[  0.300s] update     index=0 buttons=0x0000 lt=0 rt=0 l=(0,0) r=(0,0) changed=A-
[  0.450s] disconnect index=0
```

Timestamps are the scenario's `t` values (not wall-clock time), so traces are
reproducible. The optional `path` writes to a file instead of stdout.

## jsonl

```sh
vpad play --scenario examples/press_a.jsonl --backend jsonl:out.jsonl
```

Each line is one protocol message; diagnostics and the final summary go to stderr,
so stdout remains machine-readable.

## udp

```sh
# terminal 1: listen
nc -u -l 9876

# terminal 2: play
vpad play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876 --realtime
```

`udp` resolves the target once at startup, opens an IPv4 datagram socket, and sends
one JSON message per datagram. Send errors abort playback with a non-zero exit code.
No delivery acknowledgement or retransmission is implemented.

## iohid (experimental, macOS)

```sh
vpad play --scenario examples/demo.jsonl --backend iohid --realtime
```

The backend creates an `IOHIDUserDevice` with an 8-byte input report:

```text
byte 0..1 : 16-button bitmask (little-endian)
byte 2    : left stick X  (0..255; 128 center)
byte 3    : left stick Y  (0..255; 128 center)
byte 4    : right stick X (0..255; 128 center)
byte 5    : right stick Y (0..255; 128 center)
byte 6    : left trigger  (0..255)
byte 7    : right trigger (0..255)
```

Report descriptor and vendor/product IDs (Microsoft `0x045E` / `0x028E`) are in
`src/backends/backend_iohid.c`.

### Known limitations

- On modern macOS, `IOHIDUserDeviceCreateWithProperties` requires the Apple-granted
  entitlement `com.apple.developer.hid.virtual.device` (and commonly Input Monitoring).
  Ad-hoc/unsigned processes fail with `IOHIDUserDeviceCreateWithProperties failed` or
  `IOServiceOpen: 0xe00002c2`. A DriverKit HID extension is the supported alternative
  for shipping a virtual gamepad.
- The backend never attempts to bypass TCC, SIP, or AMFI. On failure `vpad` prints
  an actionable error and exits non-zero.
- Generic HID gamepads may be exposed as a raw HID device rather than as an
  `GCXboxGamepad` through GameController. Use `dump`/`jsonl`/`udp` for deterministic
  testing; use `iohid` only when the target consumes generic HID input.
- Input Monitoring permission may be required for background/open operations.

Run `vpad doctor` to see whether the current build can create an `IOHIDUserDevice`.

## Writing a backend

See `ARCHITECTURE.md` §4. In short: add `src/backends/backend_<name>.c`, declare its
constructor in `include/vpad/backend.h`, register it in `src/backends/backend.c`,
document it here, and add a smoke test.
