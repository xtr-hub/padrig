import type { ChildProcess, StdioOptions } from 'node:child_process';

export interface RunOptions {
  /** Path to the padrig executable; defaults to PADRIG_BIN or padrig on PATH. */
  binary?: string;
  cwd?: string;
  env?: Record<string, string | undefined>;
  /** Milliseconds before the CLI is terminated (SIGTERM, then SIGKILL after a
   *  short grace). On expiry a PadrigTimeoutError is thrown regardless of check.
   *  The Python wrapper expresses this timeout in seconds. */
  timeout?: number;
  /** Maximum bytes of stdout+stderr to capture (default 128 MiB). Exceeding it
   *  throws a PadrigError with code 'ENOBUFS'. */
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
  signal?: string | null;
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
}

export declare class PadrigTimeoutError extends PadrigError {
  readonly code: 'ETIMEDOUT';
  /** The timeout that elapsed, in milliseconds. */
  readonly timeout: number;
}

export declare function run(args: string[], options?: RunOptions): CommandResult;
export declare function runAsync(args: string[], options?: RunOptions): Promise<CommandResult>;
/** Start `padrig` without waiting; attach an 'error' listener for spawn failures. */
export declare function spawn(args: string[], options?: SpawnOptions): ChildProcess;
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
