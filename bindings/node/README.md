# `padrig` Node.js binding

Zero-dependency Node.js (CommonJS) API for the `padrig` deterministic gamepad
test lab. It spawns the `padrig` executable directly with `shell: false`, so
arguments are passed exactly as an argv array and there is no shell quoting
layer to worry about. It works with Node's built-in test runner, Jest, Vitest,
Mocha, or a plain CI script on macOS and Linux. TypeScript declarations ship in
`index.d.ts`.

## Install

Build the CLI first (`make`), then install the local package:

```sh
npm install ./bindings/node
```

The binding finds `padrig` via `PADRIG_BIN`, the `binary` option, or `padrig` on
`PATH`. In CI, point `PADRIG_BIN` at the exact binary you built:

```sh
export PADRIG_BIN="$PWD/build/padrig"
```

The package contains only `index.js`, `index.d.ts`, `README.md`, and
`package.json`; it has no runtime dependencies and no install scripts. Node 18.8
or newer is required.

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

// Golden snapshot: throws PadrigError on mismatch (exit 1)
padrig.expect(
  'examples/gate_matrix.jsonl',
  'tests/golden/gate_matrix.wire.jsonl',
);

// Refresh a snapshot
padrig.expect('examples/press_a.jsonl', 'press_a.wire.jsonl', { update: true });

// Async variants return promises (shown inside an async function because
// CommonJS files do not allow top-level await)
async function demoTimeline() {
  const mapped = await padrig.remapAsync('examples/demo.jsonl', {
    remapFile: 'examples/switch_layout.remap',
  });
  console.log(mapped.stdout);
}

// For long-running commands, start the process yourself and stop it when done
function startLoop() {
  const child = padrig.spawn([
    'play', '--scenario', 'examples/gate_matrix.jsonl',
    '--backend', 'ojd', '--realtime', '--loop', '--quiet',
  ], { stdio: 'inherit' });
  child.on('error', (err) => console.error('could not start padrig:', err.message));
  // Later, when the test ends: child.kill('SIGINT')
  return child;
}
```

`runAsync` waits for the process to exit, so use `spawn` (or your test
runner's process helpers) for `--loop`.

Commands return `{ args, status, signal, stdout, stderr }`. Non-zero exits
throw `PadrigError` with `.status`, `.stdout`, `.stderr`, and `.result`; pass
`check: false` to inspect a failure without throwing. A missing binary throws
`PadrigNotFoundError`.

For a long-running `--loop`, use `runAsync` (or spawn the CLI yourself) and
stop it with a signal when your test is done. The async helpers resolve only
after the process closes.

## Security and Linux notes

The wrapper never enables a shell, never passes environment values as
arguments, and does not add `PADRIG_OJD_TOKEN` or other environment variables to
errors. `PADRIG_BIN` is executed directly, so pin it to an absolute path in CI.
Result objects include stdout/stderr from `padrig`; log them only as you would
log any other test output. The package has no dependencies and no lifecycle
scripts (`npm install --ignore-scripts` works). It is plain JavaScript and runs
on Linux as well as macOS. See [`docs/security.md`](../../docs/security.md) and
[`docs/linux.md`](../../docs/linux.md).

Run the tests with:

```sh
PADRIG_BIN="$PWD/build/padrig" node --test bindings/node/test/*.test.js
```
