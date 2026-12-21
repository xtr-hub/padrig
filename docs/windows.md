# padrig on Windows

Windows is a supported platform for the core, CLI, library, and bindings, and
CI builds and tests it alongside macOS and Linux. The vigem backend publishes
a real virtual Xbox 360 controller through the ViGEmBus driver.

## Supported features

- `validate`, `remap`, `expect`, `play`, `demo`, `backends`, `doctor`, `version`
- null, dump, jsonl, udp, inject, and vigem backends
- `libpadrig.a` and the public headers
- Python and Node.js bindings (tested in CI)
- `make test`, `make test-install`, `make test-packages`

## Building

The Makefile recognizes MinGW (`MINGW64_NT`) and Git's MSYS environment
(`MSYS_NT`). The simplest setup is an MSYS2 MINGW64 shell:

```sh
pacman -S make diffutils pkg-config mingw-w64-x86_64-gcc
make clean && make
make test
```

Git Bash with a standalone MinGW-w64 toolchain works too; pass `CC=gcc` if
`cc` is not on PATH. Outputs are `build/padrig.exe` and `build/libpadrig.a`.
The Windows build links Winsock (`ws2_32`), winmm for playback pacing, and
SetupAPI for vigem bus discovery; no pthreads are needed.

`make install PREFIX=...` installs `padrig.exe`, the static library, headers,
and `padrig.pc`. The Python and Node bindings find the binary through
`PADRIG_BIN` or PATH, like on other platforms. Point `PADRIG_BIN` at
`build/padrig.exe`; the bindings use the path verbatim and do not append `.exe`.
In Git Bash/MSYS2, set `MSYS2_ARG_CONV_EXCL="DESTDIR;PREFIX"` (or pass a
Windows-style path) so MSYS does not rewrite the install prefix.

## Virtual gamepad with vigem

Install the [ViGEmBus driver](https://github.com/nefarius/ViGEmBus/releases)
once with administrator rights. padrig talks to the bus directly, without
ViGEmClient.dll or another runtime.

```sh
./build/padrig doctor    # reports "vigem bus       : ViGEmBus ready"
./build/padrig play --scenario examples/demo.jsonl --backend vigem --realtime
```

The pad appears as an Xbox 360 Controller (USB 045E:028E) in XInput slots and
in games. `disconnect`, exit, or Ctrl-C of `--loop` unplugs it. Details and
limitations are in [backends.md](backends.md).

When ViGEmBus is missing, `play` fails at open with the releases URL:

```text
padrig: vigem: ViGEmBus not found; install it from https://github.com/nefarius/ViGEmBus/releases (see docs/windows.md)
```

`padrig doctor` shows `vigem bus       : NOT READY - ViGEmBus not found` with
the same install hint. A driver that cannot be opened or is too old reports a
win32 error code instead.

## Platform-specific pieces

- ojd backend: macOS/Linux only (POSIX). On Windows it fails at open with a pointer to
  vigem; the crypto and frame formatting still compile and are unit-tested.
- iohid backend: macOS only, fails at open elsewhere.
- inject: Winsock has supported `AF_UNIX` stream sockets since Windows 10
  1803, so the same `inject:/path` spec works against a local listener.
- `--loop` stops on Ctrl-C with exit status 130, as on POSIX. The shell
  test suite skips its POSIX signal checks on Windows.
- Library embedders that write jsonl or dump to stdout must set binary mode
  themselves (`_setmode(_fileno(stdout), _O_BINARY)`); the CLI does this in
  `main`, but a library consumer owns its own stdio.

## Security and permissions

- Installing ViGEmBus needs administrator rights; playback itself runs as a
  normal user.
- The udp backend is unauthenticated, and inject connects to the socket you
  name. Use a local test listener or trusted host.
- The Python and Node bindings invoke the CLI via argv arrays. In CI, set
  `PADRIG_BIN` to an absolute path to avoid PATH shadowing.

## CI notes

The Windows job runs on `windows-latest` inside MSYS2 MINGW64 with the same
commands as the other platforms: build, full `make test`, `make test-install`,
`make test-packages`, and `scripts/check-examples.sh`. The fake OJD endpoint
test is POSIX-only and does not run there; the Python binding tests use the
MSYS2 Python.

For interface details, see [library.md](library.md) and
[verification.md](verification.md).
