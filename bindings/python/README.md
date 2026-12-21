# padrig Python binding

Python wrapper around the padrig CLI for tests and automation scripts. It is
pure Python, passes arguments to the executable as a list, and runs on macOS,
Linux, and Windows. The tests use `unittest`.

## Install

Install the CLI first with `make` or `brew install xtr-hub/padrig/padrig`, then
install this package:

```sh
pip install padrig
export PADRIG_BIN="$PWD/build/padrig"   # or put padrig on PATH
```

On Windows in Git Bash/MSYS2, `$PWD` is an MSYS path that native Python cannot
resolve; convert it with `export PADRIG_BIN="$(cygpath -m "$PWD/build/padrig.exe")"`.

From this checkout, install with `pip install ./bindings/python` instead.

The binding chooses its executable in this order: an explicit
`padrig.Padrig(binary=...)`, then `PADRIG_BIN`, then the padrig executable on `PATH`. An
absolute `PADRIG_BIN` is the most predictable choice in CI. Python 3.9 or
newer is supported. Build and install the CLI separately.

## Virtual gamepad setup

The JSONL, UDP, socket, dump, and null backends work with just the CLI. Real
virtual-gamepad backends use the platform driver or service:

- macOS: install and run [OpenJoystickDriver](https://openjoystickdriver.net/),
  enable its endpoint, and grant a control token. Provide the token through
  `PADRIG_OJD_TOKEN` or a `0600` file named by `PADRIG_OJD_TOKEN_FILE`; set
  `PADRIG_OJD_TOKEN_NAME` when the grant is not named `padrig`. Pass
  `backend="ojd"` or a profile such as `backend="ojd:generic"`.
- Windows: install the
  [ViGEmBus driver](https://github.com/nefarius/ViGEmBus/releases) once, then
  pass `backend="vigem"`. When the driver is missing, `play` raises
  `PadrigError` with the ViGEmBus releases URL, and `padrig doctor` reports
  `vigem bus       : NOT READY` with the same install hint.

`padrig doctor` reports backend and service readiness before you play. Details
are in [docs/backends.md](https://github.com/xtr-hub/padrig/blob/main/docs/backends.md),
[docs/windows.md](https://github.com/xtr-hub/padrig/blob/main/docs/windows.md),
and [docs/verification.md](https://github.com/xtr-hub/padrig/blob/main/docs/verification.md).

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

# Golden snapshot; raises PadrigError on mismatch
padrig.expect(
    "examples/gate_matrix.jsonl",
    "tests/golden/gate_matrix.wire.jsonl",
)

# Refresh a snapshot after a reviewed change
padrig.expect("examples/press_a.jsonl", "press_a.wire.jsonl", update=True)

# Reusable client with an explicit binary path
client = padrig.Padrig("/opt/padrig/bin/padrig")
mapped = client.remap("examples/demo.jsonl", remap_file="examples/switch_layout.remap")
print(mapped.stdout)

# A finite child process; call communicate() to wait and collect output
proc = client.popen(
    ["play", "--scenario", "examples/gate_matrix.jsonl", "--backend", "jsonl",
     "--repeat", "2", "--quiet"],
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
)
stdout, stderr = proc.communicate()
```

`validate`, `play`, `expect`, `remap`, and `demo` return a `CommandResult` with
`args`, `returncode`, `stdout`, `stderr`, and an `ok` property. `version()`
returns the CLI version line, for example `padrig 0.2.0`; `popen()` returns a
`subprocess.Popen`. Non-zero exits raise `PadrigError` unless you pass
`check=False`; the error has `.returncode`, `.stdout`, `.stderr`, and `.result`.
Missing binaries raise `PadrigNotFoundError`. Pass a positive `timeout=`
(seconds) to bound a call; on expiry the CLI gets SIGTERM and a short grace to
close its backend, then SIGKILL, and `PadrigTimeoutError` (a `PadrigError`
subclass) is raised with the partial output regardless of `check`. On Windows a
grandchild that keeps the pipe open past the deadline defeats CPython's
read-to-EOF `communicate`, so the partial output is lost there; POSIX keeps it.
Arguments must be strings, numbers, booleans, or paths; a bare string or other
types raise `TypeError`.

The child inherits environment variables such as `PADRIG_OJD_TOKEN`; errors
include the command's stdout and stderr. Passing `env=` to `run()` or `popen()`
replaces the whole environment, so copy `os.environ` first to keep those
variables. For a long-running `play --loop` process, keep the `Popen` handle and
send it `SIGINT` when the test ends; OJD must be configured for the ojd backend.
On Windows `send_signal(SIGINT)` does not reach a console-less child, so the
graceful exit-130 shutdown is a POSIX behavior.

## Security notes

The wrapper invokes the CLI with argv arrays. Pin `PADRIG_BIN` to an absolute
path in CI to avoid `PATH` shadowing. See
[`docs/security.md`](https://github.com/xtr-hub/padrig/blob/main/docs/security.md),
[`docs/linux.md`](https://github.com/xtr-hub/padrig/blob/main/docs/linux.md), and
[`docs/windows.md`](https://github.com/xtr-hub/padrig/blob/main/docs/windows.md).

Run the binding tests with:

```sh
PADRIG_BIN="$PWD/build/padrig" PYTHONPATH=bindings/python \
  python3 -m unittest discover -s bindings/python/tests -q
```

On Windows in Git Bash/MSYS2, set
`PADRIG_BIN="$(cygpath -m "$PWD/build/padrig.exe")"` for the same command.
