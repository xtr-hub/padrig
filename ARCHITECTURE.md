# Architecture & repository conventions

This document is the source of truth for how `padrig` is structured and how changes
must be made. Read it before editing code or adding a backend. The goal is a
small, reliable, reusable repository that stays useful outside any single
investigation or remote-play integration.

## 1. Repository boundary

- This repository is a **standalone repository**. It must build and test using
  only files inside this directory.
- Private artifacts (packet captures, screenshots, app disassembly, logs from
  third-party apps, probe dylibs, private notes) belong outside this repo. Do not
  commit them here.
- Never hard-code paths, device IDs, account data, tokens, cookies, or machine-specific
  values. Use CLI arguments, environment variables, or scenario files.
- Integration notes for a specific consumer (for example a remote-play JSON bridge)
  go in `docs/integrations/` and must describe a generic protocol, not embed secrets.

## 2. Layers and dependency direction

```text
include/padrig/        public C API (headers only; no platform code)
src/core/            portable state machine + scenario parser/remapper (C99, no OS APIs)
src/backends/        output adapters; may use POSIX / macOS APIs behind guards
src/cli/             argument parsing + orchestration; no raw parsing logic
packaging/           pkg-config template and install/packaging metadata
bindings/python/     optional zero-dependency Python wrapper around the CLI
bindings/node/       optional zero-dependency Node.js wrapper + TypeScript types
tests/               dependency-free unit/integration tests and golden snapshots
```

Dependency rules:

1. `core` must not include backend, CLI, or platform headers. It must compile on
   Linux and macOS with the same behavior.
2. Backends implement `padrig_backend_ops_t` and receive immutable device snapshots.
   Backends must not mutate gamepad state or parse scenario files.
3. The CLI owns timing, file loading, and backend selection. It never contains
   protocol-specific parsing. The static library exposes the same core and
   backend building blocks for C/C++ tests, but callers driving timed playback
   or backends are expected to mirror the CLI's orchestration rules (or just
   invoke the CLI).
4. Public headers must remain C++-compatible (`extern "C"` guards) and must not expose
   platform types (`IOHID*`, `CF*`, file descriptors) unless a dedicated optional
   backend header explicitly says so. `include/padrig/padrig.h` is the umbrella header.
5. The Python and Node bindings stay thin subprocess wrappers: argument arrays,
   no shell, no runtime dependencies, no setup/postinstall scripts. They must not
   reimplement protocol parsing or duplicate backend logic. Adding a CLI option
   that matters to test authors means updating the wrappers, their tests, and
   the binding docs.

## 3. Data model invariants

- `padrig_state_t` is the canonical input state: 16-bit XInput-style button mask,
  two 8-bit triggers, four signed 16-bit stick axes.
- Button bit assignments are part of the public contract. Do not renumber them.
  `GUIDE` uses extension bit `0x0400`, which is not part of standard XInput; all other
  bits follow XInput exactly.
- Stick axis convention: `-32768..32767`, X positive = right, Y positive = up.
  Unit inputs are `-1.0..1.0`; conversion must clamp before rounding. Never silently
  overflow `int16_t`.
- Trigger values are `0..255`; scenarios may provide numeric values in that range.
- `connect` enables a device and resets no explicit state unless a `neutral` event is
  sent; `disconnect` always resets state to neutral. Updates after disconnect do not
  change state.
- Wire JSON (`gpd_connect` / `gpd_update` / `gpd_disconnect`) is a byte-for-byte
  contract documented in `docs/protocol.md`. Changes require updating docs and tests.

## 4. Backend contract

A backend is created from a CLI spec (`name` or `name:argument`) and exposes callbacks
for `connect`, `disconnect`, `update`, and `close`:

- Callbacks are synchronous. A non-zero return is a fatal backend error reported by the CLI.
- The CLI passes the scenario timestamp (`time_s`) unchanged to callbacks.
- Backends must tolerate `connect`/`disconnect` without a prior connection and repeated
  `disconnect` calls (idempotent best effort).
- Backends must never call `exit()` or print unstructured output to stdout unless they are
  explicitly a trace/stream backend. Diagnostics go to stderr via the error buffer or `fprintf(stderr, ...)`.
- Existing backends: `null`, `dump` (human trace), `jsonl` (wire JSON lines), `udp`
  (wire JSON datagrams), `inject` (wire JSON lines to a UNIX socket), `ojd` (real
  macOS virtual gamepad through an OpenJoystickDriver endpoint), `iohid`
  (experimental entitlement-gated native virtual HID on macOS).
- New backends must:
  1. live in `src/backends/backend_<name>.c` and be declared in `include/padrig/backend.h`
     only as an internal constructor (keep public surface small);
  2. be registered in `src/backends/backend.c` and listed by `padrig backends`;
  3. have a clear failure path if the OS/entitlement is unavailable (no crash, actionable error);
  4. add unit tests where testable and a short section in `docs/backends.md`.

## 5. Scenario format and compatibility

- The JSONL scenario format is append-only: new ops/fields may be added; existing
  lines must keep their meaning. Unknown ops are rejected with a line-numbered error.
- Timestamps are non-negative seconds, non-decreasing. The loader rejects backward time.
- Parser implementation is intentionally minimal and dependency-free: flat JSON
  objects, one per line, `#` comments and blank lines ignored. Do not add a large
  JSON dependency just for scenarios; extend the tiny parser with tests.
- Keep `config/scenario.schema.json` and `docs/scenario-format.md` in sync with the
  parser (`tests/test_padrig.c` must cover at least one example per op).

## 6. Coding and build conventions

- C99, no compiler extensions unless guarded by `#ifdef __APPLE__` in backends.
- Compiler flags in `Makefile` include `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`
  (minus sign-conversion); keep the build warning-free.
- Formatting: 4 spaces, LF endings, UTF-8, trailing newline, ~100-column soft limit;
  K&R braces for functions, same-line braces for control flow. See `.editorconfig`.
- One module per concern; keep functions short and return explicit status values.
- Memory ownership: constructor returns owned pointer; `*_free`/`close` releases it.
  Scenario device state is value-owned by the caller/CLI.
- Error strings are written into caller-provided buffers (`err`, `errcap`) and are
  human-readable, lower-case, with line numbers for parser errors.
- No new third-party build dependencies. Optional system frameworks are linked only
  on the platforms that need them (`IOKit`/`CoreFoundation` on macOS; `-pthread -lm`
  on Linux/macOS). `make` builds `build/padrig`, `build/libpadrig.a`, and `build/padrig.pc`.
- `make install` installs the CLI, static library, public headers, and pkg-config
  file under `PREFIX` (respecting `DESTDIR`). Package managers should be able to
  stage that tree without running custom install scripts.
- Do not commit `build/`, binaries, logs, `.DS_Store`, or personal screenshots.

## 7. Tests and definition of done

Every change must satisfy:

```sh
make clean && make
make test
```

- `make test` runs the C unit tests, CLI validation/smoke checks, shell CLI
  regression tests (including `expect` snapshots), the fake OJD endpoint test, and
  the Python/Node binding tests when those runtimes are available.
- `make test-install` installs into a temporary prefix and compiles a small C
  consumer against the installed headers and archive. `make test-packages` builds
  and installs the Python and Node packages from their sources/tarballs.
- New behavior needs a test in `tests/test_padrig.c` or a new test file wired into
  `Makefile`. Backend or CLI flag changes also need binding coverage when they
  affect the wrapper surface.
- Bugs fixed must include a regression test where feasible.
- Update `README.md` / `docs/` for any user-visible CLI, scenario, protocol, backend,
  packaging, or security change. Golden wire snapshots live in `tests/golden/` and
  are refreshed with `padrig expect ... --update` only after reviewing the diff.
- Manual smoke commands for new backends must be documented in `docs/backends.md`.
- Documentation style: write like an engineer explaining the tool to a teammate.
  Start with the problem and a runnable example, explain choices and limits, and
  keep reference sections accurate. Avoid marketing language and unexplained
  feature lists; people remember concrete commands and failure modes.

## 8. Git conventions

- Keep `main` buildable at all times; use small, focused commits with imperative
  subjects (`feat: add udp backend`, `fix: clamp axis conversion`).
- Do not commit generated artifacts, secrets, or investigation logs.
- Never rewrite published history or force-push `main` without explicit approval.
- Tag releases only when `make test` passes on a clean checkout.

## 9. Working with automated agents and repo hygiene

- Automated contributors must read this file before editing anything in this repository.
- Keep code changes within this repository; any experiment scratch files go to the
  git-ignored `scratch/` directory and are never committed.
- Do not ask for passwords, tokens, or credentials. Use environment variables,
  pre-authorized tools, or non-privileged paths. If a privileged step is unavoidable,
  document the exact command and rationale once; never loop on prompts.
- Never modify installed third-party apps from this repo's tasks. Optional live-test
  instructions must operate on copies and document restoration commands.

## 10. Security and credential policy

- No secrets, credentials, cookies, signing identities, or tokens in the repo,
  scenarios, tests, commit messages, or logs.
- Avoid repeated privileged prompts: group any elevation behind one explicit,
  user-approved step, or use unprivileged alternatives. Prefer non-interactive,
  already-authorized mechanisms over repeated `sudo` prompts.
- The native `iohid` backend must fail closed with a clear diagnostic when the OS
  denies virtual HID creation; it must never attempt to bypass TCC, AMFI, or SIP.
- Linux code runs unprivileged: no `/dev/uinput`, kernel modules, or root
  requirements in the tool or tests. The `ojd`/`iohid` caveats belong in docs, not
  in hidden fallbacks.
- Bindings invoke the CLI with argument arrays and never `shell=True`/`shell: true`.
  Do not put environment values (especially `PADRIG_OJD_TOKEN`) into arguments or
  result messages. Packages must stay free of lifecycle/install scripts and
  third-party dependencies; `PADRIG_BIN` should be explicitly settable for CI so a
  PATH shadow cannot redirect tests.
- `make install` must never overwrite files outside `$(DESTDIR)$(PREFIX)`, and
  installed data files stay mode 0644 while executables stay 0755.

## 11. Current optional integration

`docs/integrations/remote-play-json.md` describes how the `jsonl`/`udp` backends map
to an XInput-style JSON control channel used by some remote-play clients. This is an
example integration only; core code and tests must not depend on it.
