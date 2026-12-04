# Using vpad from tests

Most of the time, calling the `vpad` command is exactly what you want. A shell
script, a CI step, a Makefile test target, and a Python or Node test can all run
the same executable and get the same deterministic result.

When your test code lives somewhere else, there are two paths:

1. **Run the CLI as a child process.** This is the recommended default for
   Python, Node.js, Go, Rust, Java, C#, Ruby, and anything else with a process
   API. The official Python and Node.js packages are thin, dependency-free
   wrappers around that idea.
2. **Link the C library directly.** Link `libvpad.a` when you are writing C or
   C++ and want the scenario parser, state machine, remapper, and backends in
   the same process. `examples/embed_c.c` is a small working example.

The CLI stays the reference implementation. It owns argument parsing, timing,
file loading, and backend selection; the library exposes the same building
blocks without forcing another language to duplicate the awkward parts.

## Build and install the CLI / C library

```sh
make
make test
make install PREFIX="$HOME/.local"
```

The install tree is intentionally boring and package-manager friendly:

```text
$PREFIX/bin/vpad
$PREFIX/lib/libvpad.a
$PREFIX/lib/pkgconfig/vpad.pc
$PREFIX/include/vpad/*.h
```

`make install` respects `DESTDIR` and `PREFIX`, so it works for `/usr/local`,
a Homebrew cellar, or a distro staging directory. `make test-install` verifies
the installed headers, archive, pkg-config file, and a program compiled against
them.

For a C program:

```sh
cc -std=c99 my_test.c $(pkg-config --cflags vpad) $(pkg-config --libs vpad) -o my_test
```

`vpad.pc` includes the platform libraries the static archive needs (`-pthread`
and `-lm`, plus `IOKit`/`CoreFoundation` on macOS). Include
`<vpad/vpad.h>` for the umbrella header, or pick individual headers such as
`<vpad/scenario.h>`, `<vpad/remap.h>`, and `<vpad/backend.h>`.

A short C program looks like this; the complete version is in
[`examples/embed_c.c`](../examples/embed_c.c):

```c
#include <vpad/vpad.h>

vpad_scenario_t scenario;
char err[512];
if (!vpad_scenario_load("examples/press_a.jsonl", &scenario, err, sizeof(err))) {
    fprintf(stderr, "load: %s\n", err);
    return 1;
}

vpad_remap_t remap;
vpad_remap_parse(&remap, "A=B,B=A", err, sizeof(err));

vpad_backend_t *backend = vpad_backend_open("jsonl", err, sizeof(err));
if (!backend) {
    /* report err */
}

vpad_device_t device;
vpad_device_init(&device, 0);
/* Feed events through vpad_scenario_apply() and the backend callbacks. */
```

If you only need to generate or inspect input, the core types in
`<vpad/gamepad.h>` and `<vpad/scenario.h>` are enough. If you need an actual
virtual gamepad, the CLI and `ojd` backend are still the shortest path: the
backend has to stay alive, perform handshakes, and clean up on disconnects.

## Python

The Python package has no runtime dependencies and no compiled extension. It
uses `subprocess` without a shell, so arguments are passed as a list.

```sh
pip install ./bindings/python
export VPAD_BIN="$PWD/build/vpad"   # or put vpad on PATH
```

```python
import vpad

vpad.validate("examples/press_a.jsonl")

result = vpad.play(
    "examples/press_a.jsonl",
    backend="jsonl",
    remap="A=B,B=A,LT=RT,RT=LT",
    repeat=2,
)
assert '"buttons":8192' in result.stdout

vpad.expect(
    "examples/gate_matrix.jsonl",
    "tests/golden/gate_matrix.wire.jsonl",
)

# Refresh a golden snapshot after an intentional change
vpad.expect("examples/press_a.jsonl", "press_a.wire.jsonl", update=True)
```

`vpad.Vpad(binary=...)` gives you a reusable client. Every command returns a
`CommandResult` (`returncode`, `stdout`, `stderr`, `args`, `ok`); a non-zero
exit raises `VpadError` unless you pass `check=False`. Missing executables
raise `VpadNotFoundError`. Use `client.popen([...])` for long-running commands
such as `play --loop`.

The full source and tests are in [`bindings/python`](../bindings/python).

## Node.js / TypeScript

The Node package is also dependency-free and uses `child_process.spawn` /
`spawnSync` with `shell: false`. It ships `index.d.ts` types.

```sh
npm install ./bindings/node
export VPAD_BIN="$PWD/build/vpad"
```

```js
const vpad = require('virtual-gamepad');

vpad.validate('examples/press_a.jsonl');

const result = vpad.play('examples/press_a.jsonl', {
  backend: 'jsonl',
  remap: 'A=B,B=A',
  repeat: 2,
});
console.log(result.stdout);

vpad.expect('examples/gate_matrix.jsonl', 'tests/golden/gate_matrix.wire.jsonl');

// Async variants return promises
const mapped = await vpad.remapAsync('examples/press_a.jsonl', {
  remap: 'A=B,B=A',
});
```

Every command has a synchronous and an `...Async` form. A failed command
throws `VpadError` (with `.status`, `.stdout`, `.stderr`, `.result`) unless
`check: false` is passed. For long chains, `run(args, options)` /
`runAsync(args, options)` take raw CLI arguments. See
[`bindings/node`](../bindings/node) for the full API and types.

## Any other language

The CLI is the stable interface. Invoke it with an argv array, not a shell
string, and read its exit code:

- `0`: success
- `1`: validation/runtime failure, or an `expect` snapshot mismatch
- `2`: bad command line or invalid options

Keep stdout clean with `--quiet` and use `--backend jsonl` when you want
machine-readable wire output. For example, in Go:

```go
cmd := exec.Command(vpadBinary,
    "play", "--scenario", scenario, "--backend", "jsonl",
    "--remap-file", remapFile, "--repeat", "3", "--quiet")
out, err := cmd.Output()
```

In Rust, `std::process::Command` works the same way; in Java, use
`ProcessBuilder`; in C#, `ProcessStartInfo.ArgumentList`. The important part is
to keep environment variables in the child environment (especially
`VPAD_OJD_TOKEN`) and never interpolate them into a command line.

## Packaging notes

- **Python:** `bindings/python` uses `setup.cfg` plus a minimal
  `pyproject.toml`, so it builds with both older setuptools and modern PEP 517
  tools. It contains no install scripts and does not bundle the C binary; the
  `vpad` executable must be installed separately and found via `VPAD_BIN` or
  `PATH`.
- **Node:** `bindings/node` ships only `index.js`, `index.d.ts`, `README.md`,
  and `package.json`. It has no dependencies and no lifecycle scripts for the
  same reason.
- **Homebrew / distro packages:** install the `make install` tree, then point
  users at `vpad` and `pkg-config vpad`. `make test-install` is a quick check
  that your staged prefix is complete.
- **Publishing:** the two binding packages are ready for PyPI/npm as ordinary
  source/wheel/npm packages once a registry namespace and release credentials
  exist. They deliberately do not contain tokens, private paths, or
  platform-specific binaries.

See also [security.md](security.md), [linux.md](linux.md), and the
[verification playbook](verification.md).
