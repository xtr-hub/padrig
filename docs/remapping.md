# Control remapping (`--remap`, `--remap-file`, `padrig remap`)

`padrig` can apply a simultaneous one-to-one control mapping to scenario events
before they reach any backend, and can write the mapped scenario back out as
canonical JSONL. Remapping is available on every command that consumes a
scenario:

```sh
padrig validate --scenario PATH [--remap SPEC | --remap-file PATH]
padrig remap --scenario PATH (--remap SPEC | --remap-file PATH) [--output PATH] [--quiet]
padrig play --scenario PATH [--backend SPEC] [--remap SPEC | --remap-file PATH] ...
padrig demo [--backend SPEC] [--remap SPEC | --remap-file PATH] ...
```

`--remap` and `--remap-file` are mutually exclusive. Remapping rewrites button
and trigger events as they are played or written; it does not modify the input
scenario file or backend protocol. The mapped state is what `dump`, `jsonl`,
`udp`, `inject`, `ojd`, and every other backend observes.

## Inline syntax (`--remap`)

`SPEC` is a comma-separated list of `SRC=DST` pairs:

- **Buttons:** any name accepted by the scenario `press`/`release`/`button` ops
  (`A`, `B`, `X`, `Y`, `LB`, `RB`, `START`, `BACK`, `GUIDE`, `L3`, `R3`,
  `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT`, plus aliases such as `L1`,
  `R1`, `VIEW`, `MENU`, `HOME`, `UP`, `DOWN`, `LEFT`, `RIGHT`).
- **Triggers:** `LT` and `RT` only. They map to each other; buttons cannot map
  to triggers and triggers cannot map to buttons.
- Names are case-insensitive; spaces around names, `=`, and commas are ignored.

Mappings are **simultaneous**, not applied left to right. A swap must list
both directions, and the mapping must form a one-to-one permutation across all
buttons and triggers; unlisted controls keep their identity mapping:

```sh
# swap A and B
--remap 'A=B,B=A'

# full Xbox <-> Switch-style layout swap (LB/RB are unchanged)
--remap 'A=B,B=A,X=Y,Y=X,LT=RT,RT=LT'

# three-way cycle
--remap 'LB=RB,RB=START,START=LB'
```

The following specs are rejected with a clear error because the mapping is not
one-to-one or mixes buttons with triggers:

```sh
--remap 'A=B'              # B is still identity, so A and B both map to B
--remap 'A=B,B=X'          # B maps to X while X remains X
--remap 'LT=RT'            # RT is still identity; specify RT=LT too
--remap 'A=RT'             # buttons and triggers are separate
--remap 'A=B,A=X'          # source A is listed twice
--remap 'A=B,B=A,'         # trailing comma
```

## Remap files (`--remap-file`)

`--remap-file PATH` reads the same `SRC=DST` pairs from a plain UTF-8 text file:

- One or more pairs per line; commas between pairs are optional.
- Blank lines are ignored.
- `#` starts a comment that runs to the end of the line, so inline comments
  work too.
- Whitespace around names, `=`, and commas is ignored.

The bundled [`examples/switch_layout.remap`](../examples/switch_layout.remap)
is a complete example:

```text
# Example remap file: swap Nintendo-style face buttons and triggers to Xbox positions.
A=B, B=A
X=Y, Y=X
LT=RT, RT=LT
```

An empty file (or one containing only comments) is rejected, as are the same
non-permutation mistakes listed above. Use `validate --remap-file PATH` to check
a mapping without playing a scenario.

## Writing mapped scenarios (`padrig remap`)

`padrig remap` applies a mapping to a scenario and writes the result as canonical
JSONL instead of playing it. This is useful for producing a fixed variant
scenario for another tool:

```sh
# write canonical remapped JSONL to stdout
./build/padrig remap --scenario examples/press_a.jsonl \
  --remap 'A=B,B=A'

# or to a file, using the bundled layout swap
./build/padrig remap --scenario examples/demo.jsonl \
  --remap-file examples/switch_layout.remap \
  --output demo_remapped.jsonl
```

- Output is canonical scenario JSONL: one object per event, comments and blank
  lines removed, fixed field order, and normalized numbers. The output passes
  `padrig validate` and can be replayed with `padrig play`.
- `--output PATH` writes to a file; the default (or `--output -`) writes to
  stdout. A one-line summary goes to stderr unless `--quiet` is given.
- The input scenario is fully loaded and every mapped event is formatted before
  the output is opened. A bad scenario or bad mapping therefore leaves an
  existing `--output` file untouched, and `--output` may safely name the same
  file as `--scenario`.
- Playing a remapped scenario file is equivalent to playing the original with
  the same `--remap` / `--remap-file` option.
- With `--repeat N` or `--loop`, the mapping is applied on every repeated pass.

## Examples

```sh
# check a mapping and a scenario together
./build/padrig validate --scenario examples/press_a.jsonl \
  --remap-file examples/switch_layout.remap

# inspect the mapped JSON stream (A press becomes B: 0x2000 = 8192)
./build/padrig play --scenario examples/press_a.jsonl --backend jsonl \
  --remap 'A=B,B=A'

# publish a remapped synthetic gamepad through OpenJoystickDriver
./build/padrig play --scenario examples/demo.jsonl --backend ojd \
  --remap 'A=B,B=A,X=Y,Y=X,LT=RT,RT=LT' --realtime
```

`--remap` / `--remap-file` apply to synthetic `padrig` scenario input. To remap a
physical controller at the macOS input layer (for example switching a
Nintendo-layout controller to Xbox button positions for a remote-play client),
configure a remapping profile in OpenJoystickDriver or another HID remapper;
`padrig` itself does not claim physical controllers.
