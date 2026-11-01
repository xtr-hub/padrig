# Control remapping (`--remap`)

`vpad` can apply a simultaneous one-to-one control mapping to scenario events
before they reach any backend. It is available on `play`, `demo`, and `validate`:

```sh
vpad validate --scenario PATH [--remap SPEC]
vpad play --scenario PATH [--backend SPEC] [--remap SPEC] ...
vpad demo [--backend SPEC] [--remap SPEC] ...
```

`--remap` does not change the scenario file or backend protocol. It rewrites
button and trigger events as they are played, so the mapped state is what
`dump`, `jsonl`, `udp`, `inject`, `ojd`, and every other backend observes.

## Syntax

`SPEC` is a comma-separated list of `SRC=DST` pairs:

- **Buttons:** any name accepted by the scenario `press`/`release`/`button` ops
  (`A`, `B`, `X`, `Y`, `LB`, `RB`, `START`, `BACK`, `GUIDE`, `L3`, `R3`,
  `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT`, plus aliases such as `L1`,
  `R1`, `VIEW`, `MENU`, `HOME`, `UP`, `DOWN`, `LEFT`, `RIGHT`).
- **Triggers:** `LT` and `RT` only. They map to each other; buttons cannot map
  to triggers and triggers cannot map to buttons.
- Names are case-insensitive; spaces around names, `=`, and commas are ignored.

Mappings are **simultaneous**, not applied left to right. A swap must list
both directions, and `SPEC` must form a one-to-one permutation across all
buttons and triggers (unlisted controls keep their identity mapping):

```sh
# swap A and B
--remap 'A=B,B=A'

# full Xbox <-> Switch-style layout swap (LB/RB are unchanged)
--remap 'A=B,B=A,X=Y,Y=X,LT=RT,RT=LT'

# three-way cycle
--remap 'LB=RB,RB=START,START=LB'
```

The following specs are rejected with a clear error because two controls would
send the same destination:

```sh
--remap 'A=B'              # B is still identity, so A and B both map to B
--remap 'A=B,B=C'          # B maps to C while C remains C
--remap 'LT=RT'            # RT is still identity; specify RT=LT too
--remap 'A=RT'             # buttons and triggers are separate
--remap 'A=B,A=C'          # source A is listed twice
--remap 'A=B,B=A,'         # trailing comma
```

Use `validate --remap SPEC` to check a mapping without playing a scenario.

## Examples

```sh
# inspect the mapped JSON stream (A press becomes B: 0x2000 = 8192)
./build/vpad play --scenario examples/press_a.jsonl --backend jsonl \
  --remap 'A=B,B=A'

# publish a remapped synthetic gamepad through OpenJoystickDriver
./build/vpad play --scenario examples/demo.jsonl --backend ojd \
  --remap 'A=B,B=A,X=Y,Y=X,LT=RT,RT=LT' --realtime
```

`--remap` applies to synthetic `vpad` scenario input. To remap a physical
controller at the macOS input layer (for example switching a Nintendo-layout
controller to Xbox button positions for a remote-play client), configure a
remapping profile in OpenJoystickDriver or another HID remapper; `vpad` itself
does not claim physical controllers.
