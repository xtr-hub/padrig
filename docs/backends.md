# Backends

Backends are selected with `--backend SPEC`. `vpad backends` prints the registry.

| Backend | Spec | Output | Notes |
|---------|------|--------|-------|
| `null` | `null` | none | no-op sink; rejects any argument |
| `dump` | `dump` or `dump:/path` | text trace | stdout by default; `-` also means stdout |
| `jsonl` | `jsonl` or `jsonl:/path` | wire JSON lines | stdout by default; `-` also means stdout |
| `udp` | `udp:host:port` (or `udp:[ipv6]:port`) | wire JSON datagrams | resolves host with `getaddrinfo`; `connect()` on a UDP socket |
| `inject` | `inject:/path` (alias `inject:unix:/path`) | wire JSON lines | connects an `AF_UNIX` `SOCK_STREAM` socket; writes `\n`-terminated objects |
| `iohid` | `iohid` | HID input reports | experimental macOS `IOHIDUserDevice` virtual gamepad; fails closed when unavailable |

## Failure behaviour

All backends are opened before playback starts. Open failures return a
human-readable, lower-case error via the CLI (for example `inject: cannot
connect to UNIX socket "/tmp/x.sock": No such file or directory`). Runtime
callback failures print a diagnostic to stderr and cause the CLI to stop with a
non-zero exit code; backends never call `exit()`.

## `inject` (UNIX socket injection)

`inject` is a small, dependency-free scenario-injection adapter for local test
harnesses: a listener creates an `AF_UNIX`/`SOCK_STREAM` socket, `vpad` connects
to it, and every connect/update/disconnect event is written as one wire JSON
line. The peer can be a probe harness running inside an injected process or any
test double.

```sh
# listener side (example): any AF_UNIX SOCK_STREAM listener that reads lines
./build/vpad play --scenario examples/gate_matrix.jsonl --backend inject:/tmp/vpad.sock
```

Constraints: the path must fit `sockaddr_un.sun_path` (103 bytes on macOS), the
listener must already be bound and listening, and the peer must read promptly
(writes are synchronous blocking writes). The backend never bypasses OS
sandboxing or permissions.

## `udp`

```sh
./build/vpad play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876
```

One JSON object per datagram. Hostname resolution happens at open; a bad host,
missing port or socket error produces an error at open.

## `iohid` (experimental, macOS)

```sh
./build/vpad play --scenario examples/demo.jsonl --backend iohid
```

Creates an `IOHIDUserDevice` with a 16-button + six 8-bit axis report
descriptor and sends input reports via `IOHIDDeviceSetReport`. On modern macOS,
`IOHIDUserDeviceCreate` usually fails without Input Monitoring permission,
`com.apple.developer.hid.virtual.device`, or a DriverKit/AMFI entitlement. When
it fails, the backend returns a clear diagnostic and other backends remain
usable. It never attempts to bypass TCC, AMFI or SIP. On non-Apple platforms
the backend is compiled as an "unavailable" stub.

## Adding a backend

Follow [ARCHITECTURE.md](../ARCHITECTURE.md) §4: implement
`src/backends/backend_<name>.c`, declare only the internal constructor in
`include/vpad/backend.h`, register it in `src/backends/backend.c`, add it to
`LIB_SRCS` in the `Makefile`, cover it in `tests/test_vpad.c`, and document it
here plus in `README.md`.
