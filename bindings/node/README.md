# padrig Node.js binding

CommonJS wrapper around the padrig CLI with TypeScript declarations in
`index.d.ts`. It launches the executable with `shell: false` and requires Node
18.8 or newer. Tests run on macOS, Linux, and Windows with Node's built-in
`node:test` runner.

## Install

Install the CLI first with `make` or `brew install xtr-hub/padrig/padrig`, then
install this package:

```sh
npm install padrig
export PADRIG_BIN="$PWD/build/padrig"
```

On Windows in Git Bash/MSYS2, `$PWD` is an MSYS path that native Node cannot
resolve; convert it with `export PADRIG_BIN="$(cygpath -m "$PWD/build/padrig.exe")"`.

From this checkout, install with `npm install ./bindings/node` instead.

The binding chooses its executable in this order: the `binary` option, then
`PADRIG_BIN`, then the padrig executable on `PATH`. The package contains `index.js`,
`index.d.ts`, `README.md`, and `package.json`.

## Virtual gamepad setup

The JSONL, UDP, socket, dump, and null backends work with just the CLI. Real
virtual-gamepad backends use the platform driver or service:

- macOS: install and run [OpenJoystickDriver](https://openjoystickdriver.net/),
  enable its endpoint, and grant a control token. Provide the token through
  `PADRIG_OJD_TOKEN` or a `0600` file named by `PADRIG_OJD_TOKEN_FILE`; set
  `PADRIG_OJD_TOKEN_NAME` when the grant is not named `padrig`. Pass
  `{ backend: 'ojd' }` or a profile such as `{ backend: 'ojd:generic' }`.
- Windows: install the
  [ViGEmBus driver](https://github.com/nefarius/ViGEmBus/releases) once, then
  pass `{ backend: 'vigem' }`. When the driver is missing, `play()` throws
  `PadrigError` with the ViGEmBus releases URL, and `padrig doctor` reports
  `vigem bus       : NOT READY` with the same install hint.

`padrig doctor` reports backend and service readiness before you play. Details
are in [docs/backends.md](https://github.com/xtr-hub/padrig/blob/main/docs/backends.md),
[docs/windows.md](https://github.com/xtr-hub/padrig/blob/main/docs/windows.md),
and [docs/verification.md](https://github.com/xtr-hub/padrig/blob/main/docs/verification.md).

## Use

```js
const assert = require('node:assert/strict');
const padrig = require('padrig');

padrig.validate('examples/press_a.jsonl');

const result = padrig.play('examples/press_a.jsonl', {
  backend: 'jsonl',
  remap: 'A=B,B=A,LT=RT,RT=LT',
  repeat: 2,
});
assert.match(result.stdout, /"buttons":8192/);

// Golden snapshot; throws PadrigError on mismatch
padrig.expect(
  'examples/gate_matrix.jsonl',
  'tests/golden/gate_matrix.wire.jsonl',
);

// Refresh a snapshot
padrig.expect('examples/press_a.jsonl', 'press_a.wire.jsonl', { update: true });

// Async variants return promises
async function demoTimeline() {
  const mapped = await padrig.remapAsync('examples/demo.jsonl', {
    remapFile: 'examples/switch_layout.remap',
  });
  console.log(mapped.stdout);
}
demoTimeline().catch((err) => {
  console.error(err);
  process.exitCode = 1;
});
```

`runAsync` and the `*Async` helpers resolve only after the process exits; use
`spawn` for long-running processes and call `child.kill('SIGINT')` when
finished. On Windows `kill()` force-terminates the child instead of delivering
a console Ctrl-C, so the graceful exit-130 shutdown is a POSIX behavior.

```js
function startLoop() {
  const child = padrig.spawn([
    'play', '--scenario', 'examples/gate_matrix.jsonl',
    '--backend', 'ojd', '--realtime', '--loop', '--quiet',
  ], { stdio: 'inherit' });
  child.on('error', (err) => console.error('could not start padrig:', err.message));
  return child;
}
```

On Windows, use `'vigem'` in place of `'ojd'` with ViGEmBus installed.

`validate`, `play`, `expect`, `remap`, and `demo` return
`{ args, status, signal, stdout, stderr }`. `version()` and `versionAsync()`
return the CLI version line, for example `padrig 0.2.0`; `spawn()` returns a
`ChildProcess`. Non-zero exits throw `PadrigError` unless you pass
`check: false`; the error has `.status`, `.stdout`, `.stderr`, and `.result`.
The sync and async helpers throw `PadrigNotFoundError` when the binary is
missing, while `spawn` emits an `'error'` event on the child. Pass a positive
`timeout` (milliseconds, at most 2^31-1 — Node's timer limit) to bound a call; on
expiry `PadrigTimeoutError` (a
`PadrigError` subclass, `code: 'ETIMEDOUT'`) is thrown with the partial output
regardless of `check`. `runAsync` sends SIGTERM and a short grace to close the
backend, then SIGKILL; the sync `run` kills immediately (SIGKILL) because
`spawnSync` cannot escalate on a timer. `maxBuffer` (positive bytes, default
128 MiB) caps captured output; exceeding it throws a `PadrigError` with
`code: 'ENOBUFS'`. Arguments must be strings, numbers, bigints, or booleans;
objects and `null`/`undefined` raise `TypeError`. The Python wrapper expresses
`timeout` in seconds.

## Security notes

The child inherits the parent environment or the custom `options.env` you
pass. Pin `PADRIG_BIN` to an absolute path in CI. See
[`docs/security.md`](https://github.com/xtr-hub/padrig/blob/main/docs/security.md),
[`docs/linux.md`](https://github.com/xtr-hub/padrig/blob/main/docs/linux.md), and
[`docs/windows.md`](https://github.com/xtr-hub/padrig/blob/main/docs/windows.md).

Run the tests with:

```sh
PADRIG_BIN="$PWD/build/padrig" node --test bindings/node/test/*.test.js
```

On Windows in Git Bash/MSYS2, set
`PADRIG_BIN="$(cygpath -m "$PWD/build/padrig.exe")"` for the same command.
