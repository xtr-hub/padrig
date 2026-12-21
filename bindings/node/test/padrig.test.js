'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const repoRoot = path.resolve(__dirname, '..', '..', '..');
process.env.PADRIG_BIN = process.env.PADRIG_BIN || path.join(repoRoot, 'build', 'padrig');

const padrig = require('..');

const tmpdir = fs.mkdtempSync(path.join(os.tmpdir(), 'padrig_node_'));
test.after(() => {
  fs.rmSync(tmpdir, { recursive: true, force: true });
});

const scenario = path.join(repoRoot, 'examples', 'press_a.jsonl');
const gate = path.join(repoRoot, 'examples', 'gate_matrix.jsonl');
const golden = path.join(repoRoot, 'tests', 'golden', 'gate_matrix.wire.jsonl');

test('version', () => {
  assert.equal(padrig.version(), 'padrig 0.2.0');
});

test('validate quiet, non-quiet and remap file', () => {
  const quiet = padrig.validate(scenario);
  assert.equal(quiet.status, 0);
  assert.equal(quiet.stdout, '');
  const loud = padrig.validate(scenario, { quiet: false });
  assert.match(loud.stdout, /ok: 8 events/);
  const mapped = padrig.validate(scenario, {
    remapFile: path.join(repoRoot, 'examples', 'switch_layout.remap'),
  });
  assert.equal(mapped.status, 0);
});

test('validate failure throws PadrigError and supports check: false', () => {
  const missing = path.join(tmpdir, 'missing.jsonl');
  assert.throws(
    () => padrig.validate(missing),
    (err) => {
      assert(err instanceof padrig.PadrigError);
      assert.equal(err.status, 1);
      assert.equal(err.returncode, 1);
      assert.match(err.stderr, /cannot open/);
      assert.equal(err.stdout, '');
      assert.equal(err.result.status, 1);
      return true;
    },
  );
  const raw = padrig.validate(missing, { check: false });
  assert.equal(raw.status, 1);
});

test('remap returns canonical JSONL', () => {
  const mapped = padrig.remap(scenario, { remap: 'A=B,B=A,LT=RT,RT=LT' });
  const lines = mapped.stdout.trimEnd().split('\n');
  assert.equal(lines.length, 8);
  assert.match(mapped.stdout, /"op":"press","button":"B"/);
  assert.match(mapped.stdout, /"op":"trigger","axis":"RT"/);
  assert.doesNotMatch(mapped.stdout, /"op":"trigger","axis":"LT"/);
});

test('play supports repeat, remap and remapFile', () => {
  const repeated = padrig.play(scenario, {
    backend: 'jsonl',
    remap: 'A=B,B=A',
    repeat: 2,
  });
  const lines = repeated.stdout.trimEnd().split('\n');
  assert.equal(lines.length, 16);
  assert.equal(lines.filter((line) => line.includes('"action":"gpd_connect"')).length, 2);
  assert.equal(lines.filter((line) => line.includes('"buttons":8192')).length, 2);
  const mappedFile = padrig.play(scenario, {
    backend: 'jsonl',
    remapFile: path.join(repoRoot, 'examples', 'switch_layout.remap'),
  });
  assert.match(mappedFile.stdout, /"buttons":8192/);
  assert.match(mappedFile.stdout, /"left_trigger":0,"right_trigger":128/);
});

test('demo supports null backend and repeat', () => {
  const result = padrig.demo({ backend: 'null', repeat: 2 });
  assert.equal(result.status, 0);
  assert.equal(result.stdout, '');
  assert.equal(result.stderr, '');
});

test('invalid mapping raises PadrigError with exit 2', () => {
  assert.throws(
    () => padrig.play(scenario, { remap: 'A=B' }),
    (err) => {
      assert(err instanceof padrig.PadrigError);
      assert.equal(err.status, 2);
      assert.match(err.stderr, /not one-to-one/);
      return true;
    },
  );
});

test('expect matches golden and reports mismatch', () => {
  const ok = padrig.expect(gate, golden, { quiet: false });
  assert.equal(ok.status, 0);
  assert.match(ok.stdout, /ok: 42 wire lines match/);

  const target = path.join(tmpdir, 'press_a.golden.jsonl');
  const updated = padrig.expect(scenario, target, { update: true });
  assert.equal(updated.status, 0);
  const direct = padrig.play(scenario, { backend: 'jsonl' }).stdout;
  assert.equal(fs.readFileSync(target, 'utf8'), direct);

  const lines = fs.readFileSync(target, 'utf8').split('\n');
  lines[0] = lines[0].replace('"index":0', '"index":2');
  const bad = path.join(tmpdir, 'bad.golden.jsonl');
  fs.writeFileSync(bad, lines.join('\n'));
  assert.throws(
    () => padrig.expect(scenario, bad),
    (err) => {
      assert(err instanceof padrig.PadrigError);
      assert.equal(err.status, 1);
      assert.match(err.stderr, /mismatch at line 1/);
      assert.match(err.stderr, /expected/);
      assert.match(err.stderr, /actual/);
      return true;
    },
  );
  assert.equal(padrig.expect(scenario, bad, { check: false }).status, 1);
  padrig.expect(scenario, bad, { update: true });
  assert.equal(padrig.expect(scenario, bad).status, 0);
});

test('expect with remap snapshots mapped output', () => {
  const target = path.join(tmpdir, 'mapped.wire.jsonl');
  padrig.expect(scenario, target, { remap: 'A=B,B=A', update: true });
  assert.match(fs.readFileSync(target, 'utf8'), /"buttons":8192/);
  padrig.expect(scenario, target, { remap: 'A=B,B=A' });
});

test('async API mirrors sync API', async () => {
  assert.equal(await padrig.versionAsync(), 'padrig 0.2.0');
  const validate = await padrig.validateAsync(scenario);
  assert.equal(validate.status, 0);
  const remapped = await padrig.remapAsync(scenario, { remap: 'A=B,B=A' });
  assert.match(remapped.stdout, /"op":"press","button":"B"/);
  const played = await padrig.playAsync(scenario, { backend: 'jsonl', repeat: 2 });
  assert.equal(played.stdout.trimEnd().split('\n').length, 16);
  const demo = await padrig.demoAsync({ backend: 'null', quiet: false });
  assert.equal(demo.status, 0);
  assert.match(demo.stderr, /played 8 events/);
  const target = path.join(tmpdir, 'async.golden.jsonl');
  await padrig.expectAsync(scenario, target, { update: true });
  const ok = await padrig.expectAsync(scenario, target);
  assert.equal(ok.status, 0);
  await assert.rejects(
    padrig.expectAsync(scenario, path.join(tmpdir, 'nope.jsonl')),
    (err) => err instanceof padrig.PadrigError && err.status === 1,
  );
});

test('missing binary throws PadrigNotFoundError in sync and async paths', async () => {
  const missing = path.join(tmpdir, 'no-such-padrig');
  assert.throws(
    () => padrig.version({ binary: missing }),
    (err) => err instanceof padrig.PadrigNotFoundError,
  );
  await assert.rejects(
    padrig.versionAsync({ binary: missing }),
    (err) => err instanceof padrig.PadrigNotFoundError,
  );
});

test('spawn streams a child process and supports signals', async () => {
  const child = padrig.spawn(
    ['play', '--scenario', scenario, '--backend', 'jsonl', '--repeat', '2', '--quiet'],
    { stdio: ['ignore', 'pipe', 'pipe'] },
  );
  let stdout = '';
  child.stdout.setEncoding('utf8');
  child.stdout.on('data', (chunk) => {
    stdout += chunk;
  });
  const code = await new Promise((resolve, reject) => {
    child.on('error', reject);
    child.on('close', resolve);
  });
  assert.equal(code, 0);
  assert.equal(stdout.trimEnd().split('\n').length, 16);
  const bad = padrig.spawn(['version'], { binary: path.join(tmpdir, 'nope') });
  const spawnError = await new Promise((resolve) => bad.on('error', resolve));
  assert.equal(spawnError.code, 'ENOENT');
});

test('raw run and token values are not echoed in output or errors', () => {
  const doctor = padrig.run(['doctor']);
  assert.equal(doctor.status, 0);
  assert.match(doctor.stdout, /doctor: basic checks passed/);
  const secret = 'secret_test_token_do_not_echo';
  const result = padrig.play(scenario, {
    backend: 'ojd',
    env: {
      ...process.env,
      PADRIG_OJD_TOKEN: secret,
      PADRIG_OJD_SOCKET: path.join(tmpdir, 'missing-ojd.sock'),
    },
    check: false,
  });
  assert.notEqual(result.status, 0);
  assert(!result.stdout.includes(secret));
  assert(!result.stderr.includes(secret));
});

test('timeout raises PadrigTimeoutError in sync and async paths', async () => {
  const opts = { backend: 'null', loop: true, realtime: true, timeout: 300 };
  assert.throws(
    () => padrig.play(scenario, opts),
    (err) => {
      assert(err instanceof padrig.PadrigTimeoutError);
      assert(err instanceof padrig.PadrigError);
      assert.equal(err.code, 'ETIMEDOUT');
      assert.equal(err.timeout, 300);
      assert.match(err.message, /timed out/);
      return true;
    },
  );
  await assert.rejects(
    padrig.playAsync(scenario, opts),
    (err) => err instanceof padrig.PadrigTimeoutError && err.code === 'ETIMEDOUT',
  );
});

test('maxBuffer overflow raises ENOBUFS in sync and async paths', async () => {
  assert.throws(
    () => padrig.play(gate, { backend: 'jsonl', maxBuffer: 16 }),
    (err) => err instanceof padrig.PadrigError && err.code === 'ENOBUFS',
  );
  await assert.rejects(
    padrig.playAsync(gate, { backend: 'jsonl', maxBuffer: 16 }),
    (err) => err instanceof padrig.PadrigError && err.code === 'ENOBUFS',
  );
});

test('non-string args are rejected', () => {
  assert.throws(() => padrig.run(['version', {}]), TypeError);
  assert.throws(() => padrig.run(['version', null]), TypeError);
});

test('bad cwd is not a missing binary', () => {
  assert.throws(
    () => padrig.version({ cwd: path.join(tmpdir, 'no-such-dir') }),
    (err) => err.code === 'ENOENT' && !(err instanceof padrig.PadrigNotFoundError),
  );
});

test('non-positive timeout and maxBuffer are rejected', async () => {
  for (const bad of [0, -5]) {
    assert.throws(() => padrig.run(['version'], { timeout: bad }), RangeError);
    await assert.rejects(padrig.runAsync(['version'], { timeout: bad }), RangeError);
    assert.throws(() => padrig.run(['version'], { maxBuffer: bad }), RangeError);
    await assert.rejects(padrig.runAsync(['version'], { maxBuffer: bad }), RangeError);
  }
});

test('high-level helpers reject non-string scenario and option values', () => {
  assert.throws(() => padrig.validate({}), TypeError);
  assert.throws(() => padrig.validate(null), TypeError);
  assert.throws(() => padrig.validate(undefined), TypeError);
  assert.throws(() => padrig.play(scenario, { speed: {} }), TypeError);
  assert.throws(() => padrig.expect(scenario, {}), TypeError);
});

test('run coerces number, boolean and bigint arguments', () => {
  const r = padrig.run(['version', 2, true, 10n], { check: false });
  assert.deepEqual(r.args, ['version', '2', 'true', '10']);
});

// A child that exits 0 before the deadline is not a timeout even if a detached
// grandchild keeps the stdout pipe open past it (the bound is on the CLI's life).
const holdPipe = `
const {spawn} = require('child_process');
spawn(process.execPath, ['-e', 'setTimeout(()=>{}, 800)'],
      {stdio:['ignore','inherit','inherit'], detached:true}).unref();
process.stdout.write('done\\n');
process.exit(0);
`;

test('async clean exit before deadline is not a timeout', async () => {
  const r = await padrig.runAsync(['-e', holdPipe], { binary: process.execPath, timeout: 200 });
  assert.equal(r.status, 0);
  assert.equal(r.stdout, 'done\n');
});

test('sync clean exit before deadline is not a timeout', () => {
  const r = padrig.run(['-e', holdPipe], { binary: process.execPath, timeout: 200 });
  assert.equal(r.status, 0);
});

test('non-finite and non-number timeout/maxBuffer are rejected', async () => {
  for (const bad of [NaN, Infinity, -Infinity, '100', true, {}]) {
    assert.throws(() => padrig.run(['version'], { timeout: bad }), RangeError);
    await assert.rejects(padrig.runAsync(['version'], { timeout: bad }), RangeError);
    assert.throws(() => padrig.run(['version'], { maxBuffer: bad }), RangeError);
    await assert.rejects(padrig.runAsync(['version'], { maxBuffer: bad }), RangeError);
  }
});

test('timeout above the 32-bit setTimeout limit is rejected', async () => {
  // setTimeout clamps anything above 2^31-1 to 1 ms, which would spuriously kill a
  // healthy CLI; the guard must reject these rather than let them become 1 ms.
  for (const bad of [2147483648, 2 ** 40, Number.MAX_SAFE_INTEGER]) {
    assert.throws(() => padrig.run(['version'], { timeout: bad }), RangeError);
    await assert.rejects(padrig.runAsync(['version'], { timeout: bad }), RangeError);
  }
  // The boundary itself is a valid timeout and must not spuriously fire.
  const r = await padrig.runAsync(['version'], { timeout: 2147483647 });
  assert.equal(r.status, 0);
});

test('async clean exit settles near the deadline, not at grandchild pipe EOF', async () => {
  const t0 = Date.now();
  const r = await padrig.runAsync(['-e', holdPipe], { binary: process.execPath, timeout: 200 });
  assert.equal(r.status, 0);
  assert.equal(r.stdout, 'done\n');
  // The grandchild holds the pipe 800 ms; settling must not wait for that EOF.
  assert.ok(Date.now() - t0 < 700, 'clean exit waited for grandchild pipe EOF');
});

// Child stays alive past the deadline while a grandchild holds the pipe: the
// timeout/overflow error must surface near the deadline, not at the grandchild EOF.
const holdAlive = (body) => `
const {spawn} = require('child_process');
spawn(process.execPath, ['-e', 'setTimeout(()=>{}, 1500)'],
      {stdio:['ignore','inherit','inherit'], detached:true}).unref();
${body}
`;

test('async timeout with a grandchild holding the pipe errors promptly', async () => {
  const t0 = Date.now();
  await assert.rejects(
    padrig.runAsync(['-e', holdAlive("process.stdout.write('partial\\n');setTimeout(()=>{},5000);")],
      { binary: process.execPath, timeout: 200 }),
    (err) => err.code === 'ETIMEDOUT' && err.stdout === 'partial\n',
  );
  // deadline 200 + grace 500 = 700 ms; the grandchild holds 1500 ms.
  assert.ok(Date.now() - t0 < 1200, 'timeout error waited for grandchild pipe EOF');
});

test('async overflow with a grandchild holding the pipe errors promptly', async () => {
  const t0 = Date.now();
  await assert.rejects(
    padrig.runAsync(['-e', holdAlive("process.stdout.write('y'.repeat(5000));setTimeout(()=>{},5000);")],
      { binary: process.execPath, timeout: 2000, maxBuffer: 100 }),
    (err) => err.code === 'ENOBUFS',
  );
  assert.ok(Date.now() - t0 < 1200, 'overflow error waited for grandchild pipe EOF');
});
