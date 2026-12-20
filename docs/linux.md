# padrig on Linux

Linux is a supported platform for the core, CLI, library, and bindings, and CI
builds and tests it alongside macOS and Windows. The virtual gamepad
backends are ojd (macOS and Linux) and vigem (Windows).

## Supported features

- `validate`, `remap`, `expect`, `play`, `demo`, `backends`, `doctor`, `version`
- null, dump, jsonl, udp, and inject backends
- `libpadrig.a` and the public headers
- Python and Node.js bindings (tested in CI)
- `make test`, `make test-install`, `make test-packages`

Build requirements are a C99 compiler (`cc`), `make`, and POSIX. The Makefile
adds `-pthread -lm` on Linux and macOS, plus the IOKit and CoreFoundation
frameworks on macOS.

```sh
make clean && make
make test
make install PREFIX="$HOME/.local"
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig:$PKG_CONFIG_PATH"
```

`pkg-config --cflags --libs padrig` reports the include path and the static
archive's platform libs. The library is distributed as a static archive.

## Platform-specific backends

- ojd backend: ordinary POSIX socket code that compiles on Linux and talks to
  an OpenJoystickDriver-compatible endpoint when one is available.
  OpenJoystickDriver itself is a macOS app that holds Apple's restricted virtual
  HID entitlement.
- iohid backend: requires macOS's restricted
  `com.apple.developer.hid.virtual.device` entitlement. On Linux it fails
  immediately with `iohid: backend requires macOS IOKit (unavailable on this
  platform)`.

For Linux games or emulators, connect a host-side adapter to jsonl or
inject and write to your preferred userspace device layer. padrig runs as
an unprivileged userspace process.

## Security and permissions on Linux

- Run padrig as your normal user. `$HOME/.local` is a suitable personal
  prefix; packagers can use `/usr/local`.
- The ojd backend reads the token from `PADRIG_OJD_TOKEN` or a 0600
  `PADRIG_OJD_TOKEN_FILE`, never from arguments; see [security.md](security.md).
- The udp backend is unauthenticated, and inject connects to the UNIX socket you
  name.
  Use a local test listener or trusted host, and keep socket files in a private
  directory.
- The Python and Node bindings invoke the CLI via argv arrays. In CI, set
  `PADRIG_BIN` to an absolute path to avoid `PATH` shadowing.

## CI notes

The repository workflow runs the same commands on Linux and macOS: build, full
`make test`, `make test-install`, `make test-packages`, and
`scripts/check-examples.sh`. If Python is missing, the timeline helper, fake
OJD test, and Python binding tests are skipped. If Node is missing, the Node
binding tests are skipped. If pip or npm is missing, the corresponding package
checks in `make test-packages` are skipped.

For interface details, see [library.md](library.md) and
[verification.md](verification.md).
