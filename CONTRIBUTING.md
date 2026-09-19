# Contributing

Thanks for helping improve `vpad`!

1. Read [ARCHITECTURE.md](ARCHITECTURE.md) first. It defines module boundaries,
   data invariants, backend rules, and repo hygiene.
2. Build and test locally:

   ```sh
   make clean && make
   make test
   ```

3. Keep pull requests small and focused. Include tests for new behavior and update
   docs for user-visible changes.
4. Do not commit build artifacts, investigation logs, screenshots, or secrets.

## Reporting issues

Please include:

- macOS/Linux version and compiler (`cc --version`)
- output of `./build/vpad backends`
- minimal scenario file and exact `vpad` command
- expected vs actual output (use `--backend dump` or `--backend jsonl` to capture)

## Commit style

Use imperative, scoped subjects where practical:

- `feat: add udp backend target parsing`
- `fix: reject backwards scenario timestamps`
- `docs: document native hid entitlement limits`
