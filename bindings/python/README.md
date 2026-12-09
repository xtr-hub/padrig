# `padrig` Python binding

A small, dependency-free Python API for the `padrig` deterministic gamepad test
lab. It runs the `padrig` executable via `subprocess` without a shell, so there
is no C extension to build, no ctypes ABI to chase, and no surprise shell
quoting. It fits pytest, unittest, or a plain CI script, and works the same way
on macOS and Linux.

## Install

Build the CLI first (`make`), then install this package from the repository:

```sh
pip install ./bindings/python
```

The binding finds `padrig` via `PADRIG_BIN`, an explicit `padrig.Padrig(binary=...)`,
or `padrig` on `PATH`. Setting an absolute `PADRIG_BIN` is the most predictable
choice in CI:

```sh
export PADRIG_BIN="$PWD/build/padrig"
```

The package has no install hooks and does not bundle a binary; upgrade `padrig`
and the binding independently. Python 3.9 or newer is supported.

## Use

```python
import subprocess
import padrig

padrig.validate("examples/press_a.jsonl")

result = padrig.play(
    "examples/press_a.jsonl",
    backend="jsonl",
    remap="A=B,B=A,LT=RT,RT=LT",
    repeat=2,
)
assert '"buttons":8192' in result.stdout

# Golden-snapshot assertion (raises padrig.PadrigError on mismatch; exit 1)
padrig.expect(
    "examples/gate_matrix.jsonl",
    "tests/golden/gate_matrix.wire.jsonl",
)

# Refresh a snapshot
padrig.expect("examples/press_a.jsonl", "press_a.wire.jsonl", update=True)

# Reusable client with an explicit binary path
client = padrig.Padrig("/opt/padrig/bin/padrig")
mapped = client.remap("examples/demo.jsonl", remap_file="examples/switch_layout.remap")
print(mapped.stdout)

# Long-running / streaming processes (for example --loop with the ojd backend)
proc = client.popen(
    ["play", "--scenario", "examples/gate_matrix.jsonl", "--backend", "ojd",
     "--realtime", "--loop", "--quiet"],
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
)
```

Every helper returns a `CommandResult(returncode, stdout, stderr, args, ok)`.
Non-zero exits raise `padrig.PadrigError` by default, with `.returncode`,
`.stdout`, `.stderr`, and `.result`; pass `check=False` to inspect failures
without exceptions. Missing binaries raise `padrig.PadrigNotFoundError`.

Environment variables such as `PADRIG_OJD_TOKEN` are inherited by the child
process. Tokens are never put in arguments by this binding, and errors carry
the command's stdout/stderr rather than your environment. For long-running
processes, remember that `proc` is a normal `subprocess.Popen`—send it
`SIGINT` when the test ends so `padrig` can close the backend cleanly.

## Linux and security notes

The binding is pure Python and uses only POSIX-friendly process APIs; it is
tested on Linux in CI. It never invokes a shell, so scenario paths and remap
specs cannot be reinterpreted by `/bin/sh`. Treat `PADRIG_BIN` like any other
executable in your test environment: pin it to an absolute path in CI so a
different `padrig` earlier in `PATH` cannot be picked up. The package has no
runtime dependencies and no setup/install scripts. See
[`docs/security.md`](../../docs/security.md) and
[`docs/linux.md`](../../docs/linux.md) for the full notes.

Run the binding tests with:

```sh
PADRIG_BIN="$PWD/build/padrig" PYTHONPATH=bindings/python \
  python3 -m unittest discover -s bindings/python/tests -q
```
