# Using padrig from tests

Most of the time, calling the `padrig` command is exactly what you want. A shell
script, a CI step, a Makefile test target, and a Python or Node test can all run
the same executable and get the same deterministic result.

When your test code lives somewhere else, there are two paths:

1. **Run the CLI as a child process.** This is the recommended default for
   Python, Node.js, Go, Rust, Java, C#, Ruby, and anything else with a process
   API. The official Python and Node.js packages are thin, dependency-free
   wrappers around that idea.
2. **Link the C library directly.** Link `libpadrig.a` when you are writing C or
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
$PREFIX/bin/padrig
$PREFIX/lib/libpadrig.a
$PREFIX/lib/pkgconfig/padrig.pc
$PREFIX/include/padrig/*.h
```

`make install` respects `DESTDIR` and `PREFIX`, so it works for `/usr/local`,
a Homebrew cellar, or a distro staging directory. `make test-install` verifies
the installed headers, archive, pkg-config file, and a program compiled against
them.

For a C program:

```sh
cc -std=c99 my_test.c $(pkg-config --cflags padrig) $(pkg-config --libs padrig) -o my_test
```

`padrig.pc` includes the platform libraries the static archive needs (`-pthread`
and `-lm`, plus `IOKit`/`CoreFoundation` on macOS). Include
`<padrig/padrig.h>` for the umbrella header, or pick individual headers such as
`<padrig/scenario.h>`, `<padrig/remap.h>`, and `<padrig/backend.h>`.

A short C program looks like this; the complete version is in
[`examples/embed_c.c`](../examples/embed_c.c):

```c
#include <padrig/padrig.h>

padrig_scenario_t scenario;
char err[512];
if (!padrig_scenario_load("examples/press_a.jsonl", &scenario, err, sizeof(err))) {
    fprintf(stderr, "load: %s\n", err);
    return 1;
}

padrig_remap_t remap;
padrig_remap_parse(&remap, "A=B,B=A", err, sizeof(err));

padrig_backend_t *backend = padrig_backend_open("jsonl", err, sizeof(err));
if (!backend) {
    /* report err */
}

padrig_device_t device;
padrig_device_init(&device, 0);
/* Feed events through padrig_scenario_apply() and the backend callbacks. */
```

If you only need to generate or inspect input, the core types in
`<padrig/gamepad.h>` and `<padrig/scenario.h>` are enough. If you need an actual
virtual gamepad, the CLI and `ojd` backend are still the shortest path: the
backend has to stay alive, perform handshakes, and clean up on disconnects.

## Python

The Python package has no runtime dependencies and no compiled extension. It
uses `subprocess` without a shell, so arguments are passed as a list.

```sh
pip install ./bindings/python
export PADRIG_BIN="$PWD/build/padrig"   # or put padrig on PATH
```

```python
import padrig

padrig.validate("examples/press_a.jsonl")

result = padrig.play(
    "examples/press_a.jsonl",
    backend="jsonl",
    remap="A=B,B=A,LT=RT,RT=LT",
    repeat=2,
)
assert '"buttons":8192' in result.stdout

padrig.expect(
    "examples/gate_matrix.jsonl",
    "tests/golden/gate_matrix.wire.jsonl",
)

# Refresh a golden snapshot after an intentional change
padrig.expect("examples/press_a.jsonl", "press_a.wire.jsonl", update=True)
```

`padrig.Padrig(binary=...)` gives you a reusable client. Every command returns a
`CommandResult` (`returncode`, `stdout`, `stderr`, `args`, `ok`); a non-zero
exit raises `PadrigError` unless you pass `check=False`. Missing executables
raise `PadrigNotFoundError`. Use `client.popen([...])` for long-running commands
such as `play --loop`.

The full source and tests are in [`bindings/python`](../bindings/python).

## Node.js / TypeScript

The Node package is also dependency-free and uses `child_process.spawn` /
`spawnSync` with `shell: false`. It ships `index.d.ts` types.

```sh
npm install ./bindings/node
export PADRIG_BIN="$PWD/build/padrig"
```

```js
const padrig = require('padrig');

padrig.validate('examples/press_a.jsonl');

const result = padrig.play('examples/press_a.jsonl', {
  backend: 'jsonl',
  remap: 'A=B,B=A',
  repeat: 2,
});
console.log(result.stdout);

padrig.expect('examples/gate_matrix.jsonl', 'tests/golden/gate_matrix.wire.jsonl');

// Async variants return promises
const mapped = await padrig.remapAsync('examples/press_a.jsonl', {
  remap: 'A=B,B=A',
});
```

Every command has a synchronous and an `...Async` form. A failed command
throws `PadrigError` (with `.status`, `.stdout`, `.stderr`, `.result`) unless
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
cmd := exec.Command(padrigBinary,
    "play", "--scenario", scenario, "--backend", "jsonl",
    "--remap-file", remapFile, "--repeat", "3", "--quiet")
out, err := cmd.Output()
```

In Rust, `std::process::Command` works the same way; in Java, use
`ProcessBuilder`; in C#, `ProcessStartInfo.ArgumentList`. The important part is
to keep environment variables in the child environment (especially
`PADRIG_OJD_TOKEN`) and never interpolate them into a command line.

## Packaging notes

- **Python:** `bindings/python` uses `setup.cfg` plus a minimal
  `pyproject.toml`, so it builds with both older setuptools and modern PEP 517
  tools. It contains no install scripts and does not bundle the C binary; the
  `padrig` executable must be installed separately and found via `PADRIG_BIN` or
  `PATH`.
- **Node:** `bindings/node` ships only `index.js`, `index.d.ts`, `README.md`,
  and `package.json`. It has no dependencies and no lifecycle scripts for the
  same reason.
- **Homebrew / distro packages:** install the `make install` tree, then point
  users at `padrig` and `pkg-config padrig`. `make test-install` is a quick check
  that your staged prefix is complete.
- **Publishing:** the two binding packages are ready for PyPI/npm as ordinary
  source/wheel/npm packages once a registry namespace and release credentials
  exist. They deliberately do not contain tokens, private paths, or
  platform-specific binaries.

See also [security.md](security.md), [linux.md](linux.md), and the
[verification playbook](verification.md).
