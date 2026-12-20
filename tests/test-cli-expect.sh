#!/bin/sh
# CLI regression tests for `padrig expect` golden wire snapshots.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
padrig=${1:-./build/padrig}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/padrig_cli_expect.XXXXXX")
# MSYS converts argv paths for native binaries; keep $tmp in the same form so
# echoed paths match the grep patterns below.
case "$(uname -s)" in
MINGW*|MSYS*) tmp=$(cygpath -m "$tmp") ;;
esac
trap 'rm -rf "$tmp"' 0 1 2 15

fail() {
    echo "test_cli_expect: $*" >&2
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

# Checked-in gate-matrix golden matches and is byte-identical to the jsonl backend.
"$padrig" expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl --quiet >"$tmp/quiet.out"
[ ! -s "$tmp/quiet.out" ] || fail "--quiet wrote a success summary"
"$padrig" expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl >"$tmp/match.out"
grep -q '^ok: 42 wire lines match tests/golden/gate_matrix.wire.jsonl$' "$tmp/match.out" ||
    fail "success summary"
"$padrig" play --scenario examples/gate_matrix.jsonl --backend jsonl --quiet \
    >"$tmp/direct_gate.jsonl"
cmp -s "$tmp/direct_gate.jsonl" tests/golden/gate_matrix.wire.jsonl ||
    fail "golden differs from play --backend jsonl output"

# --update writes the exact jsonl backend output.
"$padrig" expect --scenario examples/press_a.jsonl --expected "$tmp/press_a.golden.jsonl" \
    --update >"$tmp/update.out"
grep -q "^updated: 8 wire lines -> $tmp/press_a.golden.jsonl$" "$tmp/update.out" ||
    fail "update summary"
"$padrig" play --scenario examples/press_a.jsonl --backend jsonl --quiet \
    >"$tmp/press_a.direct.jsonl"
cmp -s "$tmp/press_a.direct.jsonl" "$tmp/press_a.golden.jsonl" ||
    fail "--update output differs from jsonl backend"
"$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/press_a.golden.jsonl" --quiet
"$padrig" expect --scenario examples/press_a.jsonl --expected "$tmp/silent.jsonl" \
    --update --quiet >"$tmp/update_silent.out"
[ ! -s "$tmp/update_silent.out" ] || fail "--update --quiet wrote output"

# A changed expected line reports both sides and exits 1, even with --quiet.
sed '1s/"index":0/"index":2/' "$tmp/press_a.golden.jsonl" >"$tmp/bad_line.jsonl"
expect_rc 1 "$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/bad_line.jsonl" --quiet
grep -q 'mismatch at line 1' "$tmp/stderr" || fail "mismatch line number"
grep -q 'expected {"action":"gpd_connect","index":2}' "$tmp/stderr" ||
    fail "expected line in diagnostic"
grep -q 'actual   {"action":"gpd_connect","index":0}' "$tmp/stderr" ||
    fail "actual line in diagnostic"
grep -q 'run with --update' "$tmp/stderr" || fail "update hint in diagnostic"
[ ! -s "$tmp/stdout" ] || fail "mismatch wrote to stdout"

# Extra lines are reported as missing and --update refreshes the snapshot.
cp "$tmp/press_a.golden.jsonl" "$tmp/extra.jsonl"
printf '{"action":"gpd_disconnect","index":0}\n' >>"$tmp/extra.jsonl"
expect_rc 1 "$padrig" expect --scenario examples/press_a.jsonl --expected "$tmp/extra.jsonl"
grep -q 'mismatch at line 9' "$tmp/stderr" || fail "extra-line mismatch location"
grep -q 'expected {"action":"gpd_disconnect","index":0}' "$tmp/stderr" ||
    fail "extra expected line diagnostic"
grep -q 'actual   <missing>' "$tmp/stderr" || fail "missing actual diagnostic"
"$padrig" expect --scenario examples/press_a.jsonl --expected "$tmp/extra.jsonl" \
    --update --quiet
"$padrig" expect --scenario examples/press_a.jsonl --expected "$tmp/extra.jsonl" --quiet

# Trailing CRLF in a checked-out golden file is accepted; trailing newline is optional.
awk '{ printf "%s\r\n", $0 }' "$tmp/press_a.golden.jsonl" >"$tmp/crlf.jsonl"
"$padrig" expect --scenario examples/press_a.jsonl --expected "$tmp/crlf.jsonl" --quiet
bytes=$(wc -c <"$tmp/press_a.golden.jsonl" | tr -d ' ')
head -c "$((bytes - 1))" "$tmp/press_a.golden.jsonl" >"$tmp/no_final_newline.jsonl"
"$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/no_final_newline.jsonl" --quiet

# Remapping is applied before asserting against the snapshot.
"$padrig" expect --scenario examples/press_a.jsonl \
    --remap 'A=B,B=A' --expected "$tmp/mapped.jsonl" --update --quiet
grep -q '"buttons":8192' "$tmp/mapped.jsonl" || fail "remapped button not in snapshot"
"$padrig" play --scenario examples/press_a.jsonl --backend jsonl --quiet \
    --remap 'A=B,B=A' >"$tmp/mapped.direct.jsonl"
cmp -s "$tmp/mapped.jsonl" "$tmp/mapped.direct.jsonl" ||
    fail "remapped snapshot differs from jsonl backend"
"$padrig" expect --scenario examples/press_a.jsonl --remap 'A=B,B=A' \
    --expected "$tmp/mapped.jsonl" --quiet
"$padrig" expect --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --expected "$tmp/mapped_file.jsonl" \
    --update --quiet
grep -q '"left_trigger":0,"right_trigger":128' "$tmp/mapped_file.jsonl" ||
    fail "remap-file trigger swap not in snapshot"
grep -q '"buttons":8192' "$tmp/mapped_file.jsonl" ||
    fail "remap-file button swap not in snapshot"
"$padrig" expect --scenario examples/press_a.jsonl \
    --remap-file examples/switch_layout.remap --expected "$tmp/mapped_file.jsonl" --quiet

# Empty scenarios and empty snapshots are valid.
: >"$tmp/empty.jsonl"
: >"$tmp/empty.golden.jsonl"
"$padrig" expect --scenario "$tmp/empty.jsonl" --expected "$tmp/empty.golden.jsonl" \
    --quiet
"$padrig" expect --scenario "$tmp/empty.jsonl" --expected "$tmp/empty.out.jsonl" \
    --update --quiet
[ ! -s "$tmp/empty.out.jsonl" ] || fail "empty scenario wrote wire output"

# Usage and I/O failures use the documented exit codes.
expect_rc 2 "$padrig" expect --expected "$tmp/press_a.golden.jsonl" --quiet
grep -q 'requires --scenario' "$tmp/stderr" || fail "missing scenario diagnostic"
expect_rc 2 "$padrig" expect --scenario examples/press_a.jsonl --quiet
grep -q 'requires --expected' "$tmp/stderr" || fail "missing expected diagnostic"
expect_rc 2 "$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/x.jsonl" --remap 'A=B,B=A' \
    --remap-file examples/switch_layout.remap --quiet
grep -q 'use either --remap SPEC or --remap-file' "$tmp/stderr" ||
    fail "conflicting remap options diagnostic"
expect_rc 2 "$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/x.jsonl" --remap 'A=B' --quiet
grep -q 'invalid --remap' "$tmp/stderr" || fail "invalid remap diagnostic"
expect_rc 2 "$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/x.jsonl" --bogus --quiet
grep -q 'unknown argument' "$tmp/stderr" || fail "unknown argument diagnostic"
expect_rc 1 "$padrig" expect --scenario "$tmp/missing.jsonl" \
    --expected "$tmp/press_a.golden.jsonl" --quiet
grep -q 'cannot open' "$tmp/stderr" || fail "missing scenario diagnostic"
expect_rc 1 "$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/missing.golden.jsonl" --quiet
grep -q 'cannot open' "$tmp/stderr" || fail "missing expected file diagnostic"
expect_rc 1 "$padrig" expect --scenario examples/press_a.jsonl \
    --expected "$tmp/no_dir/out.jsonl" --update --quiet
grep -q 'cannot open' "$tmp/stderr" || fail "unwritable update diagnostic"

echo "test_cli_expect: ok"
