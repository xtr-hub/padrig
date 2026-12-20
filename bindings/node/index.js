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
    args.push('--remap', String(options.remap));
  }
  if (options.remapFile !== undefined && options.remapFile !== null) {
    args.push('--remap-file', String(options.remapFile));
  }
}

function appendTiming(args, options) {
  if (options.realtime) args.push('--realtime');
  if (options.speed !== undefined && options.speed !== null) {
    args.push('--speed', String(options.speed));
  }
  if (options.repeat !== undefined && options.repeat !== null) {
    args.push('--repeat', String(options.repeat));
  }
  if (options.loop) args.push('--loop');
}

function validateArgs(scenario, options = {}) {
  const args = ['validate', '--scenario', String(scenario)];
  appendRemap(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function remapArgs(scenario, options = {}) {
  const args = ['remap', '--scenario', String(scenario)];
  appendRemap(args, options);
  if (options.output !== undefined && options.output !== null) {
    args.push('--output', String(options.output));
  }
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function expectArgs(scenario, expected, options = {}) {
  const args = ['expect', '--scenario', String(scenario), '--expected', String(expected)];
  if (options.update) args.push('--update');
  appendRemap(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function playArgs(scenario, options = {}) {
  const args = ['play', '--scenario', String(scenario)];
  if (options.backend !== undefined && options.backend !== null) {
    args.push('--backend', String(options.backend));
  }
  appendRemap(args, options);
  appendTiming(args, options);
  if (options.quiet !== false) args.push('--quiet');
  return args;
}

function demoArgs(options = {}) {
  const args = ['demo'];
  if (options.backend !== undefined && options.backend !== null) {
    args.push('--backend', String(options.backend));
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
  const maxBuffer = options.maxBuffer ?? DEFAULT_MAX_BUFFER;
  // spawnSync's default buffer is too small for a long replay; allow callers
  // to raise or lower this, but keep a generous default for JSONL traces.
  const res = spawnSync(binary, argv, {
    cwd: options.cwd,
    env: options.env,
    encoding: 'utf8',
    timeout: options.timeout,
    killSignal: 'SIGTERM',
    maxBuffer,
    shell: false,
  });
  if (res.error) {
    if (res.error.code === 'ENOENT' || res.error.code === 'EACCES') {
      throw new PadrigNotFoundError(`cannot execute padrig binary '${binary}': ${res.error.message}`);
    }
    if (res.error.code === 'ETIMEDOUT') {
      throw new PadrigTimeoutError(argv, {
        args: argv, status: res.status, signal: res.signal,
        stdout: res.stdout || '', stderr: res.stderr || '',
      }, options.timeout);
    }
    if (res.error.code === 'ENOBUFS') {
      throw maxBufferError(argv, {
        args: argv, status: res.status, signal: res.signal,
        stdout: res.stdout || '', stderr: res.stderr || '',
      }, maxBuffer);
    }
    throw res.error;
  }
  const result = {
    args: argv,
    status: res.status,
    signal: res.signal,
    stdout: res.stdout || '',
    stderr: res.stderr || '',
  };
  // A timeout kills with SIGTERM, leaving status null and a signal set.
  if (options.timeout != null && res.status == null && res.signal) {
    throw new PadrigTimeoutError(argv, result, options.timeout);
  }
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
    let stdout = '';
    let stderr = '';
    let bytes = 0;
    let timer = null;
    let graceTimer = null;
    let timedOut = false;
    let overflow = false;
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
    const killGracefully = () => {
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
      if (which === 'out') stdout += chunk;
      else stderr += chunk;
      bytes += Buffer.byteLength(chunk);
      if (bytes > maxBuffer && !overflow && !timedOut) {
        overflow = true;
        killGracefully();
      }
    };
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', onData('out'));
    child.stderr.on('data', onData('err'));
    if (options.timeout != null) {
      timer = setTimeout(() => {
        timedOut = true;
        killGracefully();
      }, options.timeout);
    }
    child.on('error', (err) => {
      if (err && (err.code === 'ENOENT' || err.code === 'EACCES')) {
        finish(new PadrigNotFoundError(`cannot execute padrig binary '${binary}': ${err.message}`));
      } else {
        finish(err);
      }
    });
    child.on('close', (code, signal) => {
      const result = {
        args: argv,
        status: code,
        signal: signal || null,
        stdout,
        stderr,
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
