# Contributing

Thanks for helping improve `padrig`!

1. Read [ARCHITECTURE.md](ARCHITECTURE.md) first. It defines module boundaries,
   data invariants, backend rules, and repo hygiene.
2. Build and test locally:

   ```sh
   make clean && make
   make test
   make test-install   # installs into a temporary prefix and builds a C consumer
   make test-packages  # pip/npm package smoke tests when available
   ```

3. Keep pull requests small and focused. Include tests for new behavior and update
   docs for user-visible changes. If you touch CLI flags used by the Python or
   Node bindings, update both wrappers and their tests too.
4. Write docs for the next reader: explain the problem, show a command that
   works, mention the sharp edge, and skip marketing language. Reference tables
   are fine, but lead with the story and keep the tone like a teammate's notes.
5. Security basics: keep tokens in environment variables only, pass arguments
   as arrays (never shell strings) in bindings, and do not add install scripts
   or unnecessary dependencies to the packages. Linux tests must keep working
   without root, kernel modules, or `/dev/uinput`.
6. Do not commit build artifacts, investigation logs, screenshots, or secrets.

## Reporting issues

Please include:

- macOS/Linux version and compiler (`cc --version`)
- output of `./build/padrig backends`
- minimal scenario file and exact `padrig` command
- expected vs actual output (use `--backend dump` or `--backend jsonl` to capture,
  or `padrig expect --update` to refresh a snapshot only after checking the diff)

## Commit style

Use imperative, scoped subjects where practical:

- `feat: add udp backend target parsing`
- `fix: reject backwards scenario timestamps`
- `docs: document native hid entitlement limits`

If a doc change explains a new workflow, test the commands in it (or copy them
from `make test` / CI) so the examples stay honest.
