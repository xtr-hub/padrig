import type { ChildProcess, StdioOptions } from 'node:child_process';

/** Argument values accepted by run/runAsync/spawn; coerced to strings. */
export type Arg = string | number | boolean | bigint;

export interface RunOptions {
  /** Path to the padrig executable; defaults to PADRIG_BIN or padrig on PATH. */
  binary?: string;
  cwd?: string;
  env?: Record<string, string | undefined>;
  /** Positive milliseconds before the CLI is terminated; a PadrigTimeoutError is
   *  thrown on expiry regardless of check. runAsync sends SIGTERM then SIGKILL
   *  after a short grace; the sync run() kills immediately (SIGKILL) because
   *  spawnSync cannot escalate on a timer. The Python wrapper uses seconds.
   *  Values <= 0 are rejected. */
  timeout?: number;
  /** Positive byte cap on stdout+stderr (default 128 MiB). Exceeding it throws a
   *  PadrigError with code 'ENOBUFS'. Values <= 0 are rejected. */
  maxBuffer?: number;
  /** Throw PadrigError on non-zero exit (default true). */
  check?: boolean;
}

export interface SpawnOptions {
  binary?: string;
  cwd?: string;
  env?: Record<string, string | undefined>;
  stdio?: StdioOptions;
}

export interface CommandResult {
  args: string[];
  status: number | null;
  signal: string | null;
  stdout: string;
  stderr: string;
}

export interface RemapOptions extends RunOptions {
  remap?: string;
  remapFile?: string;
}

export interface ValidateOptions extends RemapOptions {
  quiet?: boolean;
}

export interface RemapCommandOptions extends RemapOptions {
  output?: string;
  quiet?: boolean;
}

export interface ExpectOptions extends RemapOptions {
  update?: boolean;
  quiet?: boolean;
}

export interface PlayOptions extends RemapOptions {
  backend?: string;
  realtime?: boolean;
  speed?: number;
  repeat?: number;
  loop?: boolean;
  quiet?: boolean;
}

export interface DemoOptions extends RemapOptions {
  backend?: string;
  realtime?: boolean;
  speed?: number;
  repeat?: number;
  loop?: boolean;
  quiet?: boolean;
}

export declare class PadrigNotFoundError extends Error {}

export declare class PadrigError extends Error {
  readonly argsUsed: string[];
  readonly status: number | null;
  readonly returncode: number | null;
  readonly stdout: string;
  readonly stderr: string;
  readonly result: CommandResult;
  /** Set to 'ENOBUFS' when output exceeds maxBuffer. */
  readonly code?: string;
}

export declare class PadrigTimeoutError extends PadrigError {
  readonly code: 'ETIMEDOUT';
  /** The timeout that elapsed, in milliseconds. */
  readonly timeout: number;
}

export declare function run(args: Arg[], options?: RunOptions): CommandResult;
export declare function runAsync(args: Arg[], options?: RunOptions): Promise<CommandResult>;
/** Start `padrig` without waiting; attach an 'error' listener for spawn failures. */
export declare function spawn(args: Arg[], options?: SpawnOptions): ChildProcess;
export declare function version(options?: RunOptions): string;
export declare function versionAsync(options?: RunOptions): Promise<string>;
export declare function validate(scenario: string, options?: ValidateOptions): CommandResult;
export declare function validateAsync(scenario: string, options?: ValidateOptions): Promise<CommandResult>;
export declare function remap(scenario: string, options?: RemapCommandOptions): CommandResult;
export declare function remapAsync(scenario: string, options?: RemapCommandOptions): Promise<CommandResult>;
export declare function expect(scenario: string, expected: string, options?: ExpectOptions): CommandResult;
export declare function expectAsync(scenario: string, expected: string, options?: ExpectOptions): Promise<CommandResult>;
export declare function play(scenario: string, options?: PlayOptions): CommandResult;
export declare function playAsync(scenario: string, options?: PlayOptions): Promise<CommandResult>;
export declare function demo(options?: DemoOptions): CommandResult;
export declare function demoAsync(options?: DemoOptions): Promise<CommandResult>;
