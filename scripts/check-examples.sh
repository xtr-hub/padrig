#!/bin/sh
# Validate every example scenario and smoke-test play via jsonl (no network/UI).
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
[ -x build/padrig ] || make
count="$(./build/padrig play --scenario examples/gate_matrix.jsonl --backend jsonl --quiet | wc -l | tr -d ' ')"
[ "$count" -eq 38 ] || { echo "gate_matrix expected 38 jsonl lines, got $count" >&2; exit 1; }
for f in examples/*.jsonl; do
    ./build/padrig validate --scenario "$f" >/dev/null
    ./build/padrig play --scenario "$f" --backend jsonl --quiet >/dev/null
done
./build/padrig demo --backend null --quiet >/dev/null
./build/padrig backends >/dev/null
./build/padrig validate --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --quiet
./build/padrig remap --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --quiet >/dev/null
./build/padrig expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl --quiet
echo "examples ok: gate_matrix=$count lines"
