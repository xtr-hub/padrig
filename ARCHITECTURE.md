# Architecture

padrig is a standalone C99 repository. Keep it buildable and don't
commit machine paths, device IDs, tokens, logs, screenshots, or binaries.

## Layout

```text
include/padrig/      public C headers; umbrella header padrig/padrig.h
src/core/            portable state machine, scenario parser, remapper
src/backends/        dump, jsonl, udp, inject, ojd, vigem, iohid, null; registry in backend.c
src/cli/             argument parsing, timing, orchestration
packaging/           pkg-config template
bindings/python/     thin subprocess wrapper
bindings/node/       thin subprocess wrapper, TypeScript types
tests/               C tests, CLI scripts, fake OJD endpoint, golden snapshots
```

Shell scripts use kebab-case. C and Python source files use snake_case.

## Boundaries

- core uses only portable headers and builds identically on Linux, macOS, and Windows.
- Backends implement `padrig_backend_ops_t`, receive immutable device
  snapshots, and leave scenario parsing to core.
- The CLI owns timing, file loading, and backend selection.
- Public headers stay C++ compatible with `extern "C"` guards and expose no
  platform types. `include/padrig/padrig.h` is the umbrella header.
- Python and Node bindings wrap the CLI via argv arrays. Protocol logic lives
  in the library or CLI; when a CLI flag affects a wrapper, update both
  bindings and their tests.

## Data invariants

- `padrig_state_t` holds a 16-bit XInput-style button mask, two 8-bit triggers,
  and four signed 16-bit stick axes.
- Button bit assignments are a public contract and must not be renumbered.
  `GUIDE` uses extension bit `0x0400`; the other bits follow XInput.
- Stick axes run -32768 to 32767; X positive is right, Y positive is up. Unit
  inputs are -1.0 to 1.0, clamped before rounding; results fit `int16_t`.
- Triggers are 0 to 255.
- `connect` enables the device without clearing state unless a `neutral` event
  follows; `disconnect` resets state to neutral. Updates after disconnect do not
  change state.
- Wire JSON (`gpd_connect`, `gpd_update`, `gpd_disconnect`) is a byte-for-byte
  contract documented in `docs/protocol.md`. Update docs and tests when changing
  it.

## Backends

Backends are selected with `--backend SPEC` and expose callbacks for connect,
disconnect, update, and close.

- Callbacks are synchronous; a non-zero return stops playback with an error.
- On the first pass the CLI passes scenario timestamps unchanged; later passes
  add a per-pass offset.
- Connect/disconnect calls must tolerate repeated or out-of-order use.
- Backends do not call `exit()` or write stdout, except dump and jsonl.
  Diagnostics go to stderr or the error buffer.
- Existing backends: null, dump, jsonl, udp, inject, ojd, vigem, iohid.
- To add one: implement `src/backends/backend_<name>.c`, declare the internal
  constructor in `include/padrig/backend.h`, register it in
  `src/backends/backend.c`, add it to `LIB_SRCS` in the `Makefile`, test it, and
  document it in `docs/backends.md`.

## Scenario format

- Keep the JSONL format append-only. Unknown ops and backward timestamps are
  line-numbered errors.
- The parser reads one flat object per line and ignores `#` comments and blank
  lines. Extend it only with tests; keep `config/scenario.schema.json` and
  `docs/scenario-format.md` in sync.

## Build and test

- C99, warning-free with the flags in `Makefile`; code style is in `.editorconfig`.
- `make` builds `build/padrig` (`padrig.exe` on Windows), `build/libpadrig.a`, and `build/padrig.pc`.
  `make install` installs the CLI, static library, headers, and pkg-config file
  under `PREFIX`/`DESTDIR`; installed data files stay 0644, executables 0755.
- Run `make clean && make && make test`. `make test` covers the C suite, CLI
  scripts, fake OJD endpoint, and bindings when Python/Node are present.
  `make test-install` and `make test-packages` check installation and packaging.
- New behavior needs a test. Update the relevant docs and refresh golden files
  with `padrig expect ... --update` only after reviewing the diff.
- Keep code and docs direct and brief.
- Use inline code for API symbols, commands, flags, paths, JSON fields, and
  literal tokens. Keep product names, ordinary ranges, and prose plain.

## Security

- Keep tokens in environment variables.
- Keep Linux code and tests unprivileged: no root, `/dev/uinput`, or kernel
  modules. Document ojd, vigem, and iohid platform limits.
- Keep iohid reporting missing entitlements; the CLI exits non-zero.
- Pass arguments to the CLI as arrays and keep environment values out of
  arguments and error messages. Set `PADRIG_BIN` in CI.
