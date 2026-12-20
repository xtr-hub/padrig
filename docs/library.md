# Using padrig from tests

padrig is a CLI first: scripts, CI steps, Makefiles, and tests in any language
can run the same binary and get the same output.

If your tests are in C or C++, you can also link `libpadrig.a` and use the
scenario parser, state machine, remapper, and backends in-process;
[`examples/embed_c.c`](../examples/embed_c.c) is a working example. Python and
Node have thin wrappers around the CLI.

## Build and install the CLI / C library

```sh
make
make test
make install PREFIX="$HOME/.local"
```

Install tree:

```text
$PREFIX/bin/padrig   # padrig.exe on Windows
$PREFIX/lib/libpadrig.a
$PREFIX/lib/pkgconfig/padrig.pc
$PREFIX/include/padrig/*.h
```

`make install` respects `DESTDIR` and `PREFIX`, so it works for `/usr/local`,
a Homebrew cellar, or a distro staging directory. `make test-install` installs
into its own temporary prefix and verifies the headers, archive, pkg-config
file, and a compiled consumer.

For a C program:

```sh
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig:$PKG_CONFIG_PATH"
cc -std=c99 my_test.c $(pkg-config --cflags padrig) $(pkg-config --libs padrig) -o my_test
```

`padrig.pc` lists the platform libraries the static archive needs (`-pthread`
and `-lm`, plus IOKit and CoreFoundation on macOS; `ws2_32`, `winmm`, and
`setupapi` on Windows). Include
`<padrig/padrig.h>` for the umbrella header, or pick individual headers such as
`<padrig/scenario.h>`, `<padrig/remap.h>`, and `<padrig/backend.h>`.

A short C program looks like this; the complete version is in
[`examples/embed_c.c`](../examples/embed_c.c):

```c
#include <stdio.h>
#include <padrig/padrig.h>

int main(void) {
    char err[512];
    padrig_scenario_t scenario;
    if (!padrig_scenario_load("examples/press_a.jsonl", &scenario, err, sizeof(err))) {
        fprintf(stderr, "load: %s\n", err);
        return 1;
    }

    padrig_remap_t remap;
    if (!padrig_remap_parse(&remap, "A=B,B=A", err, sizeof(err))) {
        fprintf(stderr, "remap: %s\n", err);
        padrig_scenario_free(&scenario);
        return 1;
    }

    padrig_backend_t *backend = padrig_backend_open("jsonl", err, sizeof(err));
    if (!backend) {
        fprintf(stderr, "backend: %s\n", err);
        padrig_scenario_free(&scenario);
        return 1;
    }

    padrig_device_t device;
    padrig_device_init(&device, 0);
    /* For each event: call padrig_remap_apply_event(&remap, &event), then
       padrig_scenario_apply() and the backend connect/update/disconnect
       methods. See examples/embed_c.c for the full loop. */

    padrig_backend_close(backend);
    padrig_scenario_free(&scenario);
    return 0;
}
```

The core headers in `<padrig/gamepad.h>` and `<padrig/scenario.h>` support input
generation and inspection independently of a backend. Embedded callers can
drive any backend, including ojd; the caller then owns timing, signals, and
cleanup.

## Python

The Python package invokes the CLI with argv lists.

```sh
pip install padrig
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

# Refresh a golden snapshot after a reviewed change
padrig.expect("examples/press_a.jsonl", "press_a.wire.jsonl", update=True)
```

`padrig.Padrig(binary=...)` gives you a reusable client. `validate`, `play`,
`expect`, `remap`, and `demo` return a `CommandResult` with `args`, `returncode`,
`stdout`, `stderr`, and an `ok` property. A non-zero exit raises `PadrigError`
unless you pass `check=False`. Missing executables raise `PadrigNotFoundError`.
`version()` returns a string. Use `client.popen([...])` for long-running
commands such as `play --loop`; it returns a normal `subprocess.Popen`.

The full source and tests are in [`bindings/python`](../bindings/python).

## Node.js / TypeScript

The Node package uses `child_process.spawn` / `spawnSync` and ships
`index.d.ts` types.

```sh
npm install padrig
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

async function remapDemo() {
  const mapped = await padrig.remapAsync('examples/press_a.jsonl', {
    remap: 'A=B,B=A',
  });
  console.log(mapped.stdout);
}
remapDemo();
```

`validate`, `play`, `expect`, `remap`, and `demo` have synchronous and
`...Async` forms. A failed command throws `PadrigError` unless `check: false`
is passed; the error has `.status`, `.stdout`, `.stderr`, and `.result`.
`version()` and `versionAsync()` return the CLI version line. `spawn()` returns
a `ChildProcess` for long-running commands. For raw CLI arguments, use
`run(args, options)` or `runAsync(args, options)`. See
[`bindings/node`](../bindings/node) for the full API and types.

## Any other language

The CLI is the stable interface. Invoke it with an argv array and read its
exit code:

- 0: success
- 1: validation/runtime failure, a known backend that fails to open, or an `expect` snapshot mismatch
- 2: bad command line, invalid options, or an unknown backend name

Keep stdout clean with `--quiet` and use `--backend jsonl` when you want
machine-readable wire output. For example, in Go:

```go
cmd := exec.Command(padrigBinary,
    "play", "--scenario", scenario, "--backend", "jsonl",
    "--remap-file", remapFile, "--repeat", "3", "--quiet")
out, err := cmd.Output()
```

Pass `PADRIG_OJD_TOKEN` through the child's environment.

## Packaging notes

- Python: `bindings/python` uses `setup.cfg` plus a minimal `pyproject.toml`,
  compatible with older setuptools and modern PEP 517 tools. The padrig
  executable is installed separately and found via `PADRIG_BIN` or `PATH`.
- Node: `bindings/node` ships `index.js`, `index.d.ts`, `README.md`, and
  `package.json`.
- Homebrew: `brew tap xtr-hub/padrig` and `brew install padrig` install the
  CLI, library, headers, and pkg-config file. Distro packages can install the
  `make install` tree and point users at padrig and `pkg-config padrig`.
- Publishing: the packages are standard PyPI sdist/wheel and npm tarballs.

See also [security.md](security.md), [linux.md](linux.md), [windows.md](windows.md),
and the [verification playbook](verification.md).
