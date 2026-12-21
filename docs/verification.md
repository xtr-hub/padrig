# Verification playbook

padrig verifies a scenario at three levels: the state machine, the wire
protocol, and a real virtual gamepad (macOS GameController or Windows XInput).

After running `make`, sections 1 and 2 work on any machine. Sections 3 and 4
need a virtual-device backend: macOS with OpenJoystickDriver, or Windows with
the ViGEmBus driver. Section 4 also needs a remote-play host.

## 1. Scenario and state machine

Validate the scenario and inspect its state trace locally:

```sh
./build/padrig validate --scenario examples/gate_matrix.jsonl
./build/padrig play --scenario examples/gate_matrix.jsonl --backend dump --quiet
```

`examples/gate_matrix.jsonl` walks every mapped button, both triggers, and both
sticks in all four directions, then returns to neutral.
`examples/synthetic_gates.jsonl` is a shorter sweep that covers most buttons
and a few trigger and stick positions. Check dump output when deciding which
scenario fits your test.

If a failure reproduces with `--backend dump`, it is in scenario data, mapping,
or core state logic, not in a transport or device backend. You can exercise
`--remap` and `--remap-file` at this layer too.

## 2. Wire protocol and sockets

The same scenario can produce deterministic wire JSON lines, UDP datagrams, or
UNIX-socket stream lines:

```sh
# deterministic JSONL trace (42 lines for gate_matrix)
./build/padrig play --scenario examples/gate_matrix.jsonl --backend jsonl --quiet | wc -l

# assert that exact trace in CI (exit 0 match, 1 mismatch or I/O error, 2 usage)
./build/padrig expect --scenario examples/gate_matrix.jsonl \
  --expected tests/golden/gate_matrix.wire.jsonl

# refresh the golden after changing the scenario or protocol on purpose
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

`padrig expect` captures this canonical JSONL output in memory and compares it
against the expected file line by line. It works with `--remap` and
`--remap-file`, and `--update` rewrites a golden file after a reviewed change.
On mismatch it prints the first differing line with expected and actual values
and exits 1. CRLF line endings and a missing final newline are accepted.

## 3. Real virtual gamepad

### macOS with OJD

With OpenJoystickDriver running and a token configured (`PADRIG_OJD_TOKEN` or
`PADRIG_OJD_TOKEN_FILE`), padrig publishes a real Xbox Wireless Controller to
macOS through the OJD endpoint. Setup is covered in [backends.md](backends.md).
`padrig doctor` reports whether the endpoint answers before you play.

```sh
# check endpoint readiness first
./build/padrig doctor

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
speed it up.

If the virtual gamepad appears and responds in a local controller monitor, the
scenario, backend, OJD handshake, and macOS virtual-device path are working; a
remaining failure is downstream of the virtual device. If it does not appear,
check the token, endpoint socket, and OJD permissions first.

### Windows with vigem

With the ViGEmBus driver installed, padrig publishes a virtual Xbox 360
Controller to XInput. `padrig doctor` reports `vigem bus       : ViGEmBus ready`
before you play. A `NOT READY` line includes the ViGEmBus releases URL to
install the driver.

```sh
./build/padrig doctor
./build/padrig play --scenario examples/demo.jsonl --backend vigem --realtime
./build/padrig play --scenario examples/gate_matrix.jsonl --backend vigem \
  --realtime --repeat 3
```

Watch a controller monitor or poll `XInputGetState` while the scenario runs:
the pad appears in a free XInput slot, reports the expected buttons, triggers,
and stick values, and disappears after disconnect. Slow playback with
`--speed 0.1` to catch individual states. If the pad does not appear, check
the driver installation and `padrig doctor` first; if states are missing,
compare against the jsonl trace of the same scenario to separate backend
issues from scenario issues.

## 4. Full remote-play chain

To verify forwarding from this machine through a remote-play client to a host:

1. Start the remote-play session and confirm the host is reachable.
2. Start a looping synthetic sweep on the source machine, or use `--repeat N`
   for a bounded automated run:

   ```sh
   ./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd \
     --realtime --loop
   ./build/padrig play --scenario examples/gate_matrix.jsonl --backend ojd \
     --realtime --repeat 3
   ```

   On a Windows source machine, use `--backend vigem` instead.

3. On the host, watch the gamepad monitor or input diagnostic while the matrix
   cycles. Compare what arrives against the expected gate sequence.
4. If the host shows no controller at all, inspect the host-side virtual bus
   or driver initialization. If the host shows a controller but specific gates
   or directions are missing, inspect forwarding/mapping between the virtual
   device and the host input API. If every gate arrives, run a short `--repeat`
   replay of the failing scenario to confirm reproducibility.
5. Press Ctrl-C on the source side when done; padrig closes the backend and the
   virtual gamepad is removed. Exit status is 130 for SIGINT or 143 for
   SIGTERM.

To reproduce physical controller layout issues, configure the input layer's
remap profile, such as an OJD profile, and run the same synthetic sweep to
verify the resulting virtual gamepad.

## 5. Automation and cleanup

- Use `make test` and `scripts/check-examples.sh` for repository-level
  regression checks.
- Prefer `--repeat N` in scripts and `--loop` for interactive observation.
  Timestamps continue across passes, and each pass starts from a neutral
  device. See [scenario-format.md](scenario-format.md) for timing rules.

See also: [remapping.md](remapping.md), [backends.md](backends.md),
[protocol.md](protocol.md), [library.md](library.md), [linux.md](linux.md),
[windows.md](windows.md), [security.md](security.md), and
[integrations/remote-play-json.md](integrations/remote-play-json.md).
