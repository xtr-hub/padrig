'use strict';

/*
 * Node wrapper for the padrig CLI. Arguments go straight to spawn as an argv
 * array with shell disabled; protocol logic stays in the C tool.
 */

const { spawn: spawnProcess, spawnSync } = require('node:child_process');
const fs = require('node:fs');

// After SIGTERM, give the CLI this long to close its backend cleanly before SIGKILL.
const TIMEOUT_GRACE_MS = 500;
const DEFAULT_MAX_BUFFER = 128 * 1024 * 1024;
// setTimeout clamps anything above 2^31-1 to 1 ms, which would spuriously kill a
// healthy CLI; reject such timeouts rather than let them silently become 1 ms.
const MAX_TIMEOUT_MS = 2147483647;

class PadrigNotFoundError extends Error {
  constructor(message) {
    super(message);
    this.name = 'PadrigNotFoundError';
  }
}

class PadrigError extends Error {
  constructor(args, result) {
    const detail =
      (result.stderr && result.stderr.trim()) ||
      (result.stdout && result.stdout.trim()) ||
      'no output';
    super(`padrig ${args.join(' ')} failed with exit ${result.status}: ${detail}`);
    this.name = 'PadrigError';
    this.argsUsed = args.slice();
    this.status = result.status;
    this.returncode = result.status;
    this.stdout = result.stdout;
    this.stderr = result.stderr;
    this.result = result;
  }
}

class PadrigTimeoutError extends PadrigError {
  // timeout is milliseconds here (Node idiom); the Python wrapper uses seconds.
  constructor(args, result, timeout) {
    super(args, result);
    this.name = 'PadrigTimeoutError';
    this.code = 'ETIMEDOUT';
    this.timeout = timeout;
    const detail =
      (result.stderr && result.stderr.trim()) ||
      (result.stdout && result.stdout.trim()) ||
      'no output';
    this.message = `padrig ${args.join(' ')} timed out after ${timeout} ms (exit ${result.status}): ${detail}`;
  }
}

function toArgv(args) {
  return args.map((a) => {
    const t = typeof a;
    if (t === 'string' || t === 'number' || t === 'boolean' || t === 'bigint') return String(a);
    throw new TypeError(`padrig arguments must be strings or numbers, got ${t}`);
  });
}

function checkCwd(cwd) {
  if (cwd === undefined || cwd === null) return;
  let st = null;
  try {
    st = fs.statSync(cwd);
  } catch {
    st = null;
  }
  if (!st || !st.isDirectory()) {
    const err = new Error(`cwd does not exist: ${cwd}`);
    err.code = 'ENOENT';
    throw err;
  }
}

function checkOptions(options) {
  // A computed timeout that lands on 0 must not silently disable the bound
  // (spawnSync treats 0 as "no timeout"); require a positive finite number.
  // Non-finite values clamp to a 1 ms spurious timeout in async, and so do finite
  // values above 2^31-1 (setTimeout's 32-bit limit) — reject both.
  if (
    options.timeout != null &&
    (typeof options.timeout !== 'number' || !Number.isFinite(options.timeout) ||
      options.timeout <= 0 || options.timeout > MAX_TIMEOUT_MS)
  ) {
    throw new RangeError('timeout must be a positive finite number of milliseconds <= 2147483647');
  }
  if (
    options.maxBuffer != null &&
    (typeof options.maxBuffer !== 'number' || !Number.isFinite(options.maxBuffer) || options.maxBuffer <= 0)
  ) {
    throw new RangeError('maxBuffer must be a positive finite byte count');
  }
}

function maxBufferError(argv, result, maxBuffer) {
  const err = new PadrigError(argv, result);
  err.code = 'ENOBUFS';
  err.message = `padrig output exceeded maxBuffer (${maxBuffer} bytes)`;
  return err;
}

function resolveBinary(binary) {
  if (binary) return String(binary);
  if (process.env.PADRIG_BIN) return process.env.PADRIG_BIN;
  return 'padrig';
}

function appendRemap(args, options) {
  if (options.remap !== undefined && options.remap !== null) {
    args.push('--remap', options.remap);
  }
  if (options.remapFile !== undefined && options.remapFile !== null) {
    args.push('--remap-file', options.remapFile);
  }
}

function appendTiming(args, options) {
  if (options.realtime) args.push('--realtime');
  if (options.speed !== undefined && options.speed !== null) {
    args.push('--speed', options.speed);
  }
  if (options.repeat !== undefined && options.repeat !== null) {
    args.push('--repeat', options.repeat);
  }
  if (options.loop) args.push('--loop');
}

function validateArgs(scenario, options = {}) {
  const args = ['validate', '--scenario', scenario];
  appendRemap(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function remapArgs(scenario, options = {}) {
  const args = ['remap', '--scenario', scenario];
  appendRemap(args, options);
  if (options.output !== undefined && options.output !== null) {
    args.push('--output', options.output);
  }
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function expectArgs(scenario, expected, options = {}) {
  const args = ['expect', '--scenario', scenario, '--expected', expected];
  if (options.update) args.push('--update');
  appendRemap(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function playArgs(scenario, options = {}) {
  const args = ['play', '--scenario', scenario];
  if (options.backend !== undefined && options.backend !== null) {
    args.push('--backend', options.backend);
  }
  appendRemap(args, options);
  appendTiming(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function demoArgs(options = {}) {
  const args = ['demo'];
  if (options.backend !== undefined && options.backend !== null) {
    args.push('--backend', options.backend);
  }
  appendRemap(args, options);
  appendTiming(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function run(args, options = {}) {
  const binary = resolveBinary(options.binary);
  const argv = toArgv(args);
  checkCwd(options.cwd);
  checkOptions(options);
  const maxBuffer = options.maxBuffer ?? DEFAULT_MAX_BUFFER;
  // spawnSync's default buffer is too small for a long replay; allow callers
  // to raise or lower this, but keep a generous default for JSONL traces.
  // spawnSync cannot escalate a kill on a timer, so use SIGKILL to guarantee
  // the call returns; runAsync/Python do SIGTERM -> grace -> SIGKILL instead.
  const res = spawnSync(binary, argv, {
    cwd: options.cwd,
    env: options.env,
    encoding: 'utf8',
    timeout: options.timeout,
    killSignal: 'SIGKILL',
    maxBuffer,
    shell: false,
  });
  if (res.error) {
    const code = res.error.code;
    if (code === 'ENOENT' || code === 'EACCES') {
      throw new PadrigNotFoundError(`cannot execute padrig binary '${binary}': ${res.error.message}`);
    }
    if (code === 'ENOBUFS') {
      throw maxBufferError(argv, {
        args: argv, status: res.status, signal: res.signal,
        stdout: res.stdout || '', stderr: res.stderr || '',
      }, maxBuffer);
    }
    // spawnSync can report ETIMEDOUT after the CLI already exited cleanly (a
    // grandchild holding the pipe delays EOF past the deadline). Only an actual
    // kill (status null) is a timeout; a clean exit falls through to the result.
    if (code === 'ETIMEDOUT' && res.status === null) {
      throw new PadrigTimeoutError(argv, {
        args: argv, status: res.status, signal: res.signal,
        stdout: res.stdout || '', stderr: res.stderr || '',
      }, options.timeout);
    }
    if (code !== 'ETIMEDOUT') throw res.error;
  }
  const result = {
    args: argv,
    status: res.status,
    signal: res.signal,
    stdout: res.stdout || '',
    stderr: res.stderr || '',
  };
  // Timeout is classified by spawnSync's ETIMEDOUT error above; a signal death
  // without that error is an external kill, not a timeout (matches runAsync).
  if (result.status !== 0 && options.check !== false) {
    throw new PadrigError(argv, result);
  }
  return result;
}

function runAsync(args, options = {}) {
  return new Promise((resolve, reject) => {
    const binary = resolveBinary(options.binary);
    const argv = toArgv(args);
    try {
      checkCwd(options.cwd);
    } catch (err) {
      reject(err);
      return;
    }
    checkOptions(options);
    const maxBuffer = options.maxBuffer ?? DEFAULT_MAX_BUFFER;
    let child;
    try {
      child = spawnProcess(binary, argv, {
        cwd: options.cwd,
        env: options.env,
        stdio: ['ignore', 'pipe', 'pipe'],
        shell: false,
      });
    } catch (err) {
      if (err.code === 'ENOENT' || err.code === 'EACCES') {
        reject(new PadrigNotFoundError(`cannot execute padrig binary '${binary}': ${err.message}`));
      } else {
        reject(err);
      }
      return;
    }
    const outChunks = [];
    const errChunks = [];
    let bytes = 0;
    let timer = null;
    let graceTimer = null;
    let timedOut = false;
    let overflow = false;
    let killing = false;
    let settled = false;
    const finish = (err, value) => {
      if (settled) return;
      settled = true;
      if (timer) clearTimeout(timer);
      if (graceTimer) clearTimeout(graceTimer);
      if (err) reject(err);
      else resolve(value);
    };
    // SIGTERM lets the CLI close its backend cleanly; escalate after a grace.
    // Idempotent: overflow and timeout may both want to kill, but only the
    // first cause should arm the grace timer.
    const killGracefully = () => {
      if (killing) return;
      killing = true;
      child.kill('SIGTERM');
      graceTimer = setTimeout(() => {
        try {
          child.kill('SIGKILL');
        } catch {
          /* already gone */
        }
      }, TIMEOUT_GRACE_MS);
    };
    const onData = (which) => (chunk) => {
      (which === 'out' ? outChunks : errChunks).push(chunk);
      bytes += chunk.length; // raw bytes, before UTF-8 decode (matches spawnSync)
      if (bytes > maxBuffer && !overflow && !timedOut) {
        overflow = true;
        killGracefully();
      }
    };
    child.stdout.on('data', onData('out'));
    child.stderr.on('data', onData('err'));
    if (options.timeout != null) {
      timer = setTimeout(() => {
        if (overflow) return; // overflow already caused the kill; keep ENOBUFS
        // The bound is on the CLI's lifetime, not pipe EOF: a child that already
        // exited (even if a grandchild still holds the pipe) is not a timeout.
        // Settle from captured output and drop the streams rather than wait for
        // 'close', which a grandchild could hold open indefinitely.
        if (child.exitCode !== null || child.signalCode !== null) {
          child.stdout.destroy();
          child.stderr.destroy();
          settle(child.exitCode, child.signalCode);
          return;
        }
        timedOut = true;
        killGracefully();
      }, options.timeout);
    }
    const settle = (code, signal) => {
      if (settled) return; // 'exit' and 'close' both fire on timeout/overflow
      const result = {
        args: argv,
        status: code,
        signal: signal || null,
        stdout: Buffer.concat(outChunks).toString('utf8'),
        stderr: Buffer.concat(errChunks).toString('utf8'),
      };
      if (timedOut) {
        finish(new PadrigTimeoutError(argv, result, options.timeout));
        return;
      }
      if (overflow) {
        finish(maxBufferError(argv, result, maxBuffer));
        return;
      }
      if (code !== 0 && options.check !== false) {
        finish(new PadrigError(argv, result));
        return;
      }
      finish(null, result);
    };
    child.on('error', (err) => {
      if (err && (err.code === 'ENOENT' || err.code === 'EACCES')) {
        finish(new PadrigNotFoundError(`cannot execute padrig binary '${binary}': ${err.message}`));
      } else {
        finish(err);
      }
    });
    child.on('close', (code, signal) => settle(code, signal));
    // Once the CLI is gone a grandchild holding the pipe must not delay the
    // timeout/overflow error until pipe EOF; settle from what we captured.
    child.on('exit', (code, signal) => {
      if (timedOut || overflow) {
        child.stdout.destroy();
        child.stderr.destroy();
        settle(code, signal);
      }
    });
  });
}

function spawnPadrig(args, options = {}) {
  const binary = resolveBinary(options.binary);
  const argv = toArgv(args);
  // Inherit stdio by default so `spawn(['play', ..., '--loop'])` behaves like
  // running the command in a terminal; tests can pass ['ignore', 'pipe', 'pipe'].
  return spawnProcess(binary, argv, {
    cwd: options.cwd,
    env: options.env,
    stdio: options.stdio || 'inherit',
    shell: false,
  });
}

function version(options = {}) {
  return run(['version'], options).stdout.trim();
}

async function versionAsync(options = {}) {
  const result = await runAsync(['version'], options);
  return result.stdout.trim();
}

function validate(scenario, options = {}) {
  return run(validateArgs(scenario, options), options);
}

function validateAsync(scenario, options = {}) {
  return runAsync(validateArgs(scenario, options), options);
}

function remap(scenario, options = {}) {
  return run(remapArgs(scenario, options), options);
}

function remapAsync(scenario, options = {}) {
  return runAsync(remapArgs(scenario, options), options);
}

function expect(scenario, expected, options = {}) {
  return run(expectArgs(scenario, expected, options), options);
}

function expectAsync(scenario, expected, options = {}) {
  return runAsync(expectArgs(scenario, expected, options), options);
}

function play(scenario, options = {}) {
  return run(playArgs(scenario, options), options);
}

function playAsync(scenario, options = {}) {
  return runAsync(playArgs(scenario, options), options);
}

function demo(options = {}) {
  return run(demoArgs(options), options);
}

function demoAsync(options = {}) {
  return runAsync(demoArgs(options), options);
}

module.exports = {
  PadrigError,
  PadrigNotFoundError,
  PadrigTimeoutError,
  demo,
  demoAsync,
  expect,
  expectAsync,
  play,
  playAsync,
  remap,
  remapAsync,
  run,
  runAsync,
  spawn: spawnPadrig,
  validate,
  validateAsync,
  version,
  versionAsync,
};
