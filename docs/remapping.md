# Control remapping

padrig can apply a one-to-one control mapping to scenario events before they
reach a backend. `--remap` and `--remap-file` work with `validate`, `expect`,
`play`, and `demo`. `padrig remap` writes the mapped scenario as canonical JSONL.

```sh
padrig validate --scenario PATH [--remap SPEC | --remap-file PATH] [--quiet]
padrig expect --scenario PATH --expected PATH [--update] [--remap SPEC | --remap-file PATH] [--quiet]
padrig remap --scenario PATH (--remap SPEC | --remap-file PATH) [--output PATH] [--quiet]
padrig play --scenario PATH [--backend SPEC] [--remap SPEC | --remap-file PATH] ...
padrig demo [--backend SPEC] [--remap SPEC | --remap-file PATH] ...
```

`--remap` and `--remap-file` are mutually exclusive. Remapping rewrites button
and trigger events as they are played or written; input scenario files and
backend protocols remain unchanged. With `play --repeat` or `play --loop`, the
mapping is applied on every pass.

## Inline syntax with --remap

`SPEC` is a comma-separated list of `SRC=DST` pairs. Buttons accept the same
names and aliases as scenario operations; `docs/scenario-format.md` has the full
list. Triggers are `LT` and `RT` only. They map to each other; buttons cannot map
to triggers and triggers cannot map to buttons. Names are case-insensitive, and
spaces around names, `=`, and commas are ignored.

Mappings are simultaneous. A swap must list both directions, and the mapping
must form a one-to-one permutation across all buttons and triggers. Unlisted
controls keep their identity mapping:

```sh
# swap A and B
--remap 'A=B,B=A'

# Xbox-style face-button and trigger swap (LB/RB are unchanged)
--remap 'A=B,B=A,X=Y,Y=X,LT=RT,RT=LT'

# three-way cycle
--remap 'LB=RB,RB=START,START=LB'
```

The following specs are rejected:

```sh
--remap 'A=B'              # duplicate target B
--remap 'A=B,B=X'          # duplicate target X
--remap 'LT=RT'            # missing inverse
--remap 'A=RT'             # mixed control kinds
--remap 'A=B,A=X'          # duplicate source A
--remap 'A=B,B=A,'         # trailing comma
```

## Remap files with --remap-file

`--remap-file PATH` reads the same `SRC=DST` pairs from a plain UTF-8 text file:

- Separate pairs with commas, or put each pair on its own line. Commas are
  required between pairs on the same line.
- Blank lines are ignored.
- `#` starts a comment that runs to the end of the line, so inline comments
  work too.
- Whitespace around names, `=`, and commas is ignored.

The bundled [`examples/switch_layout.remap`](../examples/switch_layout.remap)
is an example:

```text
# Example remap file: swap Nintendo-style face buttons and triggers to Xbox positions.
A=B, B=A
X=Y, Y=X
LT=RT, RT=LT
```

Empty files and comment-only files are rejected, as are the same
non-permutation mistakes listed above.

## Writing mapped scenarios with padrig remap

`padrig remap` applies a mapping to a scenario and writes the result as canonical
JSONL:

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
- `--output PATH` writes to a file. By default, or with `--output -`, output
  goes to stdout. A one-line summary goes to stderr unless `--quiet` is given.
- The input scenario is loaded and every mapped event is formatted before the
  output is opened. `--output` may equal `--scenario`.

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
