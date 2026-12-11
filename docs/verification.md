# Verification playbook

`padrig` is most valuable as a layered, hardware-free verification tool: the same
scenario can be checked at the state-machine level, at the wire-protocol level,
and then replayed as a real virtual Xbox-style gamepad through macOS
GameController and a remote-play or application chain. When input is missing,
this narrows the failure to a specific layer before physical hardware is
involved.

All commands below use bundled examples and generic transports, so they work on
any machine with the repository built (`make`).

## 1. Scenario and state machine (no I/O)

Before chasing a virtual device or a remote host, make sure the scenario means
what you think it means. Validate it and look at its exact state trace locally:

```sh
./build/padrig validate --scenario examples/gate_matrix.jsonl
./build/padrig play --scenario examples/gate_matrix.jsonl --backend dump --quiet
```

`examples/gate_matrix.jsonl` walks every button, both triggers, and both sticks
in all four directions, then returns to neutral. `examples/synthetic_gates.jsonl`
is a longer sweep for the same gates.

If a failure reproduces with `--backend dump`, it is in scenario data, mapping,
or core state logic (`--remap` / `--remap-file` can be checked at this layer),
not in a transport or device backend.

## 2. Wire protocol and sockets

The same scenario can produce deterministic wire JSON lines, UDP datagrams, or
UNIX-socket stream lines without creating any device:

```sh
# deterministic JSONL trace (38 lines for gate_matrix)
./build/padrig play --scenario examples/gate_matrix.jsonl --backend jsonl --quiet | wc -l

# assert that exact trace in CI (exit 0 match, 1 mismatch or I/O error, 2 usage)
./build/padrig expect --scenario examples/gate_matrix.jsonl \
  --expected tests/golden/gate_matrix.wire.jsonl

# refresh the golden after an intentional scenario or protocol change
./build/padrig expect --scenario examples/gate_matrix.jsonl \
  --expected tests/golden/gate_matrix.wire.jsonl --update

# compare a mapping change at the wire level
./build/padrig play --scenario examples/press_a.jsonl --backend jsonl --quiet \
  --remap-file examples/switch_layout.remap

# send to a listener or inject into a local socket bridge
./build/padrig play --scenario examples/press_a.jsonl --backend udp:127.0.0.1:9876
./build/padrig play --scenario examples/press_a.jsonl --backend inject:/tmp/padrig.sock
```

Use this layer for protocol regression tests, bridge tests, and expected-trace
snapshots. `examples/gate_matrix.jsonl` gives full gate coverage in a fixed
order.

`padrig expect` captures this canonical `jsonl` output in memory and compares it
against the expected file line by line. It works with `--remap` / `--remap-file`
and supports `--update` to rewrite a golden file after an intentional change.
On a mismatch it prints only the first differing line, with both expected and
actual versions, and exits 1; `--quiet` suppresses success output but never
failure diagnostics. CRLF expected files and an omitted final newline are
accepted, so snapshots survive common checkout settings.

## 3. Real virtual gamepad layer (macOS + OJD)

With OpenJoystickDriver running and `PADRIG_OJD_TOKEN` exported (see
[backends.md](backends.md)), `padrig` publishes a real `Xbox Wireless Controller`
to macOS through the OJD endpoint, with no `padrig` entitlement and no modified
applications:

```sh
# one-shot smoke test (press A, trigger, stick, neutral, disconnect)
./build/padrig play --scenario examples/demo.jsonl --backend ojd --realtime

# repeat the full gate matrix three times
./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd \
  --realtime --repeat 3

# keep cycling until Ctrl-C, then cleanly remove the virtual gamepad
./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd \
  --realtime --loop
```

While the loop runs, the target application's controller list or a GameController
observer should show one Xbox-style gamepad and receive the gate sweep. Use
`--speed 0.5` to slow playback down for visual inspection, or `--speed 2` to
speed it up. `--quiet` suppresses only `padrig`'s stderr summary.

If the virtual gamepad appears and responds in a local controller monitor, the
scenario, backend, OJD handshake, and macOS virtual-device path are working; a
remaining failure is downstream of the virtual device. If it does not appear,
check the token, endpoint socket, and OJD permissions first.

## 4. Full remote-play chain

To verify forwarding from this machine through a remote-play client to a host:

1. Start the remote-play session and confirm the host is reachable.
2. Start a looping synthetic sweep on the source machine (or use `--repeat N`
   for a bounded automated run):

   ```sh
   ./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd \
     --realtime --loop
   ```

3. On the host, watch the gamepad monitor or input diagnostic while the matrix
   cycles. Compare what arrives against the expected gate sequence.
4. If the host shows **no controller at all**, inspect the host-side virtual bus
   or driver initialization. If the host shows a controller but **specific gates
   or directions are missing**, inspect forwarding/mapping between the virtual
   device and the host input API. If every gate arrives, run a short `--repeat`
   replay of the failing scenario to confirm reproducibility.
5. Press Ctrl-C on the source side when done; `padrig` closes the backend and the
   virtual gamepad is removed. Exit status is `130` for SIGINT or `143` for
   SIGTERM.

Physical controller layout issues are best reproduced separately: configure the
input layer's remap profile (for example in OpenJoystickDriver) and use the same
synthetic sweep to verify the resulting virtual gamepad. `padrig` scenario
remapping (`--remap`, `--remap-file`) is for test scenarios; it does not claim
or modify physical controllers.

## 5. Automation and cleanup

- Use `make test` and `scripts/check-examples.sh` for repository-level regression
  checks; `--backend jsonl`/`null` tests need no hardware.
- Keep tokens only in environment variables (for example `PADRIG_OJD_TOKEN`), never
  in scenarios, scripts, logs, or commits.
- Prefer `--repeat N` in scripts and `--loop` for interactive observation.
- `--realtime` controls pacing; `--speed F` scales that clock; repeated passes
  continue timestamps from the previous pass. `--loop` requires a scenario with
  a positive final timestamp so it cannot spin at `t=0`.

See also: [remapping.md](remapping.md), [backends.md](backends.md),
[protocol.md](protocol.md), [library.md](library.md) (using the CLI from
Python/Node/C and package installs), [linux.md](linux.md),
[security.md](security.md), and
[integrations/remote-play-json.md](integrations/remote-play-json.md).
