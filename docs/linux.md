# padrig on Linux

Linux is a first-class platform for the core, CLI, library, and bindings. CI
builds and tests on both `ubuntu-latest` and `macos-latest`. The one thing that
does not exist on Linux is a native "real virtual Xbox controller" backend,
because `padrig` deliberately does not ship a kernel driver or ask for elevated
permissions.

## What works

- `validate`, `remap`, `expect`, `play`, `demo`, `backends`, `doctor`, `version`
- `null`, `dump`, `jsonl`, `udp`, and `inject` backends
- `libpadrig.a` and the public headers
- Python and Node.js bindings (tested in CI)
- `make test`, `make test-install`, `make test-packages`

Build requirements are a C99 compiler (`cc`), `make`, and POSIX. The default
Makefile detects Linux and links `-pthread -lm`; macOS also adds the IOKit and
CoreFoundation frameworks. No third-party libraries are needed.

```sh
make clean && make
make test
make install PREFIX="$HOME/.local"
```

`pkg-config --cflags --libs padrig` reports the right include path and the static
archive's platform libs. The library is a static archive today, which is
intentional: it keeps distribution and cross-compilation simple.

## What is macOS-only

- **`ojd` backend:** the code compiles on Linux because it is ordinary POSIX
  socket code, and it can talk to an OpenJoystickDriver-compatible endpoint if
  you actually have one. OpenJoystickDriver itself is a macOS app that holds
  Apple's restricted virtual HID entitlement, so on Linux there is nothing to
  connect to. Use it on macOS for real `GCController` / XInput-style virtual
  devices.
- **`iohid` backend:** requires macOS's restricted
  `com.apple.developer.hid.virtual.device` entitlement. On Linux it fails
  immediately with `iohid: backend requires macOS IOKit (unavailable on this
  platform)`; it does not attempt to create a kernel device.

If you need a Linux game or emulator to see a virtual pad, keep that work in a
host-side adapter (for example a bridge consuming `jsonl` or `inject` and
writing to your preferred userspace device layer). `padrig` stays an unprivileged
input generator, which is what makes it usable in CI and remote test runners.
It never opens `/dev/uinput`, loads modules, or needs `sudo`.

## Security and permissions on Linux

- Run `padrig` as your normal user. `make install PREFIX="$HOME/.local"` is the
  least surprising option on shared machines; install in `/usr/local` with
  normal package permissions if you are packaging it.
- The CLI never reads credentials itself. When using an OJD-compatible endpoint
  (mostly on macOS), put the token in `PADRIG_OJD_TOKEN`, never in arguments or
  scenario files. See [security.md](security.md).
- `udp` has no authentication and `inject` trusts anyone who can write to the
  target UNIX socket. Point them at a local test listener or a trusted host,
  and keep socket files under a private directory.
- The Python and Node bindings use argv arrays and never a shell. If they
  cannot find `padrig` on `PATH`, set `PADRIG_BIN` to an absolute path—especially
  in CI—so a different executable cannot shadow the one you intended to test.

## CI notes

The repository workflow runs the same commands on Linux and macOS: build, full
`make test` (including the Python and Node binding tests), `make test-install`,
`make test-packages`, and `scripts/check-examples.sh`. If Python or Node is
missing on a development machine, those optional binding tests are skipped,
but the C test suite and CLI checks still run.

For interface details, see [library.md](library.md) and
[verification.md](verification.md).
