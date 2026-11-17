#!/bin/sh
# Validate every example scenario and smoke-test play via jsonl (no network/UI).
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
[ -x build/vpad ] || make
count="$(./build/vpad play --scenario examples/gate_matrix.jsonl --backend jsonl --quiet | wc -l | tr -d ' ')"
[ "$count" -eq 36 ] || { echo "gate_matrix expected 36 jsonl lines, got $count" >&2; exit 1; }
for f in examples/*.jsonl; do
    ./build/vpad validate --scenario "$f" >/dev/null
    ./build/vpad play --scenario "$f" --backend jsonl --quiet >/dev/null
done
./build/vpad demo --backend null --quiet >/dev/null
./build/vpad backends >/dev/null
./build/vpad validate --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --quiet
./build/vpad remap --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --quiet >/dev/null
./build/vpad expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl --quiet
echo "examples ok: gate_matrix=$count lines"
