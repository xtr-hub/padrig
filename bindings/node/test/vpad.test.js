'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const repoRoot = path.resolve(__dirname, '..', '..', '..');
process.env.VPAD_BIN = process.env.VPAD_BIN || path.join(repoRoot, 'build', 'vpad');

const vpad = require('..');

const tmpdir = fs.mkdtempSync(path.join(os.tmpdir(), 'vpad_node_'));
test.after(() => {
  fs.rmSync(tmpdir, { recursive: true, force: true });
});

const scenario = path.join(repoRoot, 'examples', 'press_a.jsonl');
const gate = path.join(repoRoot, 'examples', 'gate_matrix.jsonl');
const golden = path.join(repoRoot, 'tests', 'golden', 'gate_matrix.wire.jsonl');

test('version', () => {
  assert.equal(vpad.version(), 'vpad 0.1.0');
});

test('validate quiet, non-quiet and remap file', () => {
  const quiet = vpad.validate(scenario);
  assert.equal(quiet.status, 0);
  assert.equal(quiet.stdout, '');
  const loud = vpad.validate(scenario, { quiet: false });
  assert.match(loud.stdout, /ok: 8 events/);
  const mapped = vpad.validate(scenario, {
    remapFile: path.join(repoRoot, 'examples', 'switch_layout.remap'),
  });
  assert.equal(mapped.status, 0);
});

test('validate failure throws VpadError and supports check: false', () => {
  const missing = path.join(tmpdir, 'missing.jsonl');
  assert.throws(
    () => vpad.validate(missing),
    (err) => {
      assert(err instanceof vpad.VpadError);
      assert.equal(err.status, 1);
      assert.equal(err.returncode, 1);
      assert.match(err.stderr, /cannot open/);
      assert.equal(err.stdout, '');
      assert.equal(err.result.status, 1);
      return true;
    },
  );
  const raw = vpad.validate(missing, { check: false });
  assert.equal(raw.status, 1);
});

test('remap returns canonical JSONL', () => {
  const mapped = vpad.remap(scenario, { remap: 'A=B,B=A,LT=RT,RT=LT' });
  const lines = mapped.stdout.trimEnd().split('\n');
  assert.equal(lines.length, 8);
  assert.match(mapped.stdout, /"op":"press","button":"B"/);
  assert.match(mapped.stdout, /"op":"trigger","axis":"RT"/);
  assert.doesNotMatch(mapped.stdout, /"op":"trigger","axis":"LT"/);
});

test('play supports repeat, remap and remapFile', () => {
  const repeated = vpad.play(scenario, {
    backend: 'jsonl',
    remap: 'A=B,B=A',
    repeat: 2,
  });
  const lines = repeated.stdout.trimEnd().split('\n');
  assert.equal(lines.length, 16);
  assert.equal(lines.filter((line) => line.includes('"action":"gpd_connect"')).length, 2);
  assert.equal(lines.filter((line) => line.includes('"buttons":8192')).length, 2);
  const mappedFile = vpad.play(scenario, {
    backend: 'jsonl',
    remapFile: path.join(repoRoot, 'examples', 'switch_layout.remap'),
  });
  assert.match(mappedFile.stdout, /"buttons":8192/);
  assert.match(mappedFile.stdout, /"left_trigger":0,"right_trigger":128/);
});

test('demo supports null backend and repeat', () => {
  const result = vpad.demo({ backend: 'null', repeat: 2 });
  assert.equal(result.status, 0);
  assert.equal(result.stdout, '');
  assert.equal(result.stderr, '');
});

test('invalid mapping raises VpadError with exit 2', () => {
  assert.throws(
    () => vpad.play(scenario, { remap: 'A=B' }),
    (err) => {
      assert(err instanceof vpad.VpadError);
      assert.equal(err.status, 2);
      assert.match(err.stderr, /not one-to-one/);
      return true;
    },
  );
});

test('expect matches golden and reports mismatch', () => {
  const ok = vpad.expect(gate, golden, { quiet: false });
  assert.equal(ok.status, 0);
  assert.match(ok.stdout, /ok: 38 wire lines match/);

  const target = path.join(tmpdir, 'press_a.golden.jsonl');
  const updated = vpad.expect(scenario, target, { update: true });
  assert.equal(updated.status, 0);
  const direct = vpad.play(scenario, { backend: 'jsonl' }).stdout;
  assert.equal(fs.readFileSync(target, 'utf8'), direct);

  const lines = fs.readFileSync(target, 'utf8').split('\n');
  lines[0] = lines[0].replace('"index":0', '"index":2');
  const bad = path.join(tmpdir, 'bad.golden.jsonl');
  fs.writeFileSync(bad, lines.join('\n'));
  assert.throws(
    () => vpad.expect(scenario, bad),
    (err) => {
      assert(err instanceof vpad.VpadError);
      assert.equal(err.status, 1);
      assert.match(err.stderr, /mismatch at line 1/);
      assert.match(err.stderr, /expected/);
      assert.match(err.stderr, /actual/);
      return true;
    },
  );
  assert.equal(vpad.expect(scenario, bad, { check: false }).status, 1);
  vpad.expect(scenario, bad, { update: true });
  assert.equal(vpad.expect(scenario, bad).status, 0);
});

test('expect with remap snapshots mapped output', () => {
  const target = path.join(tmpdir, 'mapped.wire.jsonl');
  vpad.expect(scenario, target, { remap: 'A=B,B=A', update: true });
  assert.match(fs.readFileSync(target, 'utf8'), /"buttons":8192/);
  vpad.expect(scenario, target, { remap: 'A=B,B=A' });
});

test('async API mirrors sync API', async () => {
  assert.equal(await vpad.versionAsync(), 'vpad 0.1.0');
  const validate = await vpad.validateAsync(scenario);
  assert.equal(validate.status, 0);
  const remapped = await vpad.remapAsync(scenario, { remap: 'A=B,B=A' });
  assert.match(remapped.stdout, /"op":"press","button":"B"/);
  const played = await vpad.playAsync(scenario, { backend: 'jsonl', repeat: 2 });
  assert.equal(played.stdout.trimEnd().split('\n').length, 16);
  const demo = await vpad.demoAsync({ backend: 'null', quiet: false });
  assert.equal(demo.status, 0);
  assert.match(demo.stderr, /played 8 events/);
  const target = path.join(tmpdir, 'async.golden.jsonl');
  await vpad.expectAsync(scenario, target, { update: true });
  const ok = await vpad.expectAsync(scenario, target);
  assert.equal(ok.status, 0);
  await assert.rejects(
    vpad.expectAsync(scenario, path.join(tmpdir, 'nope.jsonl')),
    (err) => err instanceof vpad.VpadError && err.status === 1,
  );
});

test('missing binary throws VpadNotFoundError in sync and async paths', async () => {
  const missing = path.join(tmpdir, 'no-such-vpad');
  assert.throws(
    () => vpad.version({ binary: missing }),
    (err) => err instanceof vpad.VpadNotFoundError,
  );
  await assert.rejects(
    vpad.versionAsync({ binary: missing }),
    (err) => err instanceof vpad.VpadNotFoundError,
  );
});

test('spawn streams a child process and supports signals', async () => {
  const child = vpad.spawn(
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
  const bad = vpad.spawn(['version'], { binary: path.join(tmpdir, 'nope') });
  const spawnError = await new Promise((resolve) => bad.on('error', resolve));
  assert.equal(spawnError.code, 'ENOENT');
});

test('raw run and token values are not echoed in output or errors', () => {
  const doctor = vpad.run(['doctor']);
  assert.equal(doctor.status, 0);
  assert.match(doctor.stdout, /doctor: basic checks passed/);
  const secret = 'secret_test_token_do_not_echo';
  const result = vpad.play(scenario, {
    backend: 'ojd',
    env: {
      ...process.env,
      VPAD_OJD_TOKEN: secret,
      VPAD_OJD_SOCKET: path.join(tmpdir, 'missing-ojd.sock'),
    },
    check: false,
  });
  assert.notEqual(result.status, 0);
  assert(!result.stdout.includes(secret));
  assert(!result.stderr.includes(secret));
});
