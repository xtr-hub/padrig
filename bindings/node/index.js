'use strict';

/*
 * Thin Node wrapper around the padrig CLI. Arguments go straight into spawn as
 * an argv array (never a shell string), so paths and remap specs cannot be
 * reinterpreted by a shell. Keeping this file boring is deliberate: the CLI is
 * the reference implementation, and other test languages can use the same
 * exit codes and JSONL output without a native addon.
 */

const { spawn: spawnProcess, spawnSync } = require('node:child_process');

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
  const argv = args.map(String);
  // spawnSync's default buffer is too small for a long replay; allow callers
  // to raise or lower this, but keep a generous default for JSONL traces.
  const res = spawnSync(binary, argv, {
    cwd: options.cwd,
    env: options.env,
    encoding: 'utf8',
    timeout: options.timeout,
    maxBuffer: options.maxBuffer || 128 * 1024 * 1024,
    shell: false,
  });
  if (res.error) {
    if (res.error.code === 'ENOENT' || res.error.code === 'EACCES') {
      throw new PadrigNotFoundError(`cannot execute padrig binary '${binary}': ${res.error.message}`);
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
  if (result.status !== 0) {
    if (options.check !== false) throw new PadrigError(argv, result);
  }
  return result;
}

function runAsync(args, options = {}) {
  return new Promise((resolve, reject) => {
    const binary = resolveBinary(options.binary);
    const argv = args.map(String);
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
    let timer = null;
    let timedOut = false;
    let settled = false;
    const finish = (err, value) => {
      if (settled) return;
      settled = true;
      if (timer) clearTimeout(timer);
      if (err) reject(err);
      else resolve(value);
    };
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', (chunk) => {
      stdout += chunk;
    });
    child.stderr.on('data', (chunk) => {
      stderr += chunk;
    });
    if (options.timeout !== undefined && options.timeout !== null) {
      timer = setTimeout(() => {
        timedOut = true;
        child.kill('SIGKILL');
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
        const err = new Error(`padrig timed out after ${options.timeout} ms`);
        err.code = 'ETIMEDOUT';
        err.result = result;
        finish(err);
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
  const argv = args.map(String);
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
