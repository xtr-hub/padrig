#!/bin/sh
# CLI regression tests for --remap-file and `padrig remap`.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
padrig=${1:-./build/padrig}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/padrig_cli_remap.XXXXXX")
trap 'rm -rf "$tmp"' 0 1 2 15

fail() {
    echo "test_cli_remap: $*" >&2
    exit 1
}

expect_rc() {
    want=$1
    shift
    set +e
    "$@" >"$tmp/stdout" 2>"$tmp/stderr"
    got=$?
    set -e
    [ "$got" -eq "$want" ] || fail "expected exit $want, got $got: $*"
}

# Bundled remap file works with validate, play, demo, and remap.
"$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --quiet
"$padrig" play --scenario examples/press_a.jsonl --backend jsonl \
    --remap-file examples/switch_layout.remap --quiet >"$tmp/play.jsonl"
grep -q '"buttons":8192' "$tmp/play.jsonl" ||
    fail "A/B swap via --remap-file was not applied by play"
"$padrig" demo --backend null --remap-file examples/switch_layout.remap --quiet

# Comments, blank lines, inline commas, and whitespace all parse from a remap file.
cat >"$tmp/map.remap" <<'EOF'
# comment line

A=B, B=A    # inline comment
  X=Y
Y=X
LT=RT,RT=LT
EOF
"$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file "$tmp/map.remap" --quiet

# `padrig remap` writes canonical JSONL to stdout.
"$padrig" remap --scenario examples/press_a.jsonl --remap 'A=B,B=A' \
    --quiet >"$tmp/remapped_stdout.jsonl"
[ "$(wc -l <"$tmp/remapped_stdout.jsonl" | tr -d ' ')" -eq 8 ] ||
    fail "padrig remap stdout line count"
grep -q '^{"t":0.1,"op":"press","button":"B"}$' "$tmp/remapped_stdout.jsonl" ||
    fail "padrig remap did not rewrite press A to press B"
grep -q '^{"t":0.100,"op":"press"' "$tmp/remapped_stdout.jsonl" &&
    fail "padrig remap did not canonicalize timestamps"

# Mapping with `padrig remap --remap-file` then playing the result is equivalent
# to playing the original scenario with `--remap-file` directly.
"$padrig" remap --scenario examples/demo.jsonl \
    --remap-file examples/switch_layout.remap --output "$tmp/demo_mapped.jsonl" --quiet
"$padrig" validate --scenario "$tmp/demo_mapped.jsonl" --quiet
"$padrig" play --scenario examples/demo.jsonl --backend jsonl \
    --remap-file examples/switch_layout.remap --quiet >"$tmp/direct.jsonl"
"$padrig" play --scenario "$tmp/demo_mapped.jsonl" --backend jsonl \
    --quiet >"$tmp/via_file.jsonl"
cmp -s "$tmp/direct.jsonl" "$tmp/via_file.jsonl" ||
    fail "remap-then-play differs from direct play --remap-file"

# `--output -` explicitly selects stdout; stderr summary is suppressed by --quiet.
"$padrig" remap --scenario examples/press_a.jsonl --remap 'A=B,B=A' \
    --output - --quiet >"$tmp/dash.jsonl" 2>"$tmp/dash.err"
[ ! -s "$tmp/dash.err" ] || fail "--quiet still wrote a summary to stderr"
cmp -s "$tmp/dash.jsonl" "$tmp/remapped_stdout.jsonl" ||
    fail "--output - differs from default stdout output"

# Scenario loads before output opens.
cp examples/press_a.jsonl "$tmp/inplace.jsonl"
"$padrig" remap --scenario "$tmp/inplace.jsonl" --remap 'A=B,B=A' \
    --output "$tmp/inplace.jsonl" --quiet
grep -q '"button":"B"' "$tmp/inplace.jsonl" || fail "in-place remap did not rewrite input"

# Usage and configuration errors.
expect_rc 2 "$padrig" remap --scenario examples/press_a.jsonl --quiet
grep -q 'requires --remap' "$tmp/stderr" || fail "missing remap diagnostic"

expect_rc 2 "$padrig" remap --scenario examples/press_a.jsonl --remap 'A=B,B=A' \
    --remap-file examples/switch_layout.remap --quiet
grep -q 'use either --remap SPEC or --remap-file' "$tmp/stderr" ||
    fail "conflicting remap options diagnostic"

printf 'A=B\n' >"$tmp/invalid.remap"
expect_rc 2 "$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file "$tmp/invalid.remap" --quiet
grep -q 'invalid --remap-file' "$tmp/stderr" || fail "invalid remap file diagnostic"
grep -q 'not one-to-one' "$tmp/stderr" || fail "invalid remap file reason"

expect_rc 2 "$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file "$tmp/no_such.remap" --quiet
grep -q 'cannot open' "$tmp/stderr" || fail "missing remap file diagnostic"

printf '# only comments\n\n' >"$tmp/empty.remap"
expect_rc 2 "$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file "$tmp/empty.remap" --quiet
grep -q 'empty remap specification' "$tmp/stderr" || fail "empty remap file diagnostic"

# An embedded NUL must fail closed, not silently truncate the mapping at the NUL.
printf 'A=B,B=A\000JUNK\n' >"$tmp/nul.remap"
expect_rc 2 "$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file "$tmp/nul.remap" --quiet
grep -q 'embedded NUL' "$tmp/stderr" || fail "NUL remap file diagnostic"

# A stray 0x1A must be content the parser rejects, not a Windows text-mode EOF
# that silently truncates the mapping (binary read, mirrors the NUL case).
printf 'A=B,B=A\032X=Y,Y=X\n' >"$tmp/sub.remap"
expect_rc 2 "$padrig" validate --scenario examples/press_a.jsonl \
    --remap-file "$tmp/sub.remap" --quiet
grep -q "multiple '=' in remap mapping" "$tmp/stderr" || fail "0x1A remap file diagnostic"

# A leading UTF-8 BOM (Windows Notepad/PowerShell) is encoding, not content: strip
# it on line 1 so a BOM-prefixed remap file parses like a scenario does.
printf '\357\273\277A=B,B=A\n' >"$tmp/bom.remap"
"$padrig" play --scenario examples/press_a.jsonl --backend jsonl \
    --remap-file "$tmp/bom.remap" --quiet >"$tmp/bom_play.jsonl"
grep -q '"buttons":8192' "$tmp/bom_play.jsonl" ||
    fail "BOM-prefixed remap file was not applied"

# Failed remap leaves existing output intact.
printf 'keep\n' >"$tmp/keep.jsonl"
expect_rc 1 "$padrig" remap --scenario "$tmp/missing.jsonl" --remap 'A=B,B=A' \
    --output "$tmp/keep.jsonl" --quiet
[ "$(cat "$tmp/keep.jsonl")" = "keep" ] || fail "existing output was truncated on error"

expect_rc 1 "$padrig" remap --scenario examples/press_a.jsonl --remap 'A=B,B=A' \
    --output "$tmp/no_dir/out.jsonl" --quiet
grep -q 'cannot open' "$tmp/stderr" || fail "unwritable output diagnostic"

echo "test_cli_remap: ok"
