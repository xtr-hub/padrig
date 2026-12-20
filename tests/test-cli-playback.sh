#!/bin/sh
# CLI regression tests for --repeat and --loop playback.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
padrig=${1:-./build/padrig}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/padrig_cli_playback.XXXXXX")
case "$(uname -s)" in
MINGW*|MSYS*) tmp=$(cygpath -m "$tmp") ;;
esac
loop_pid=
term_pid=
cleanup() {
    for p in "$loop_pid" "$term_pid"; do
        [ -n "$p" ] && kill -TERM "$p" 2>/dev/null || true
    done
    rm -rf "$tmp"
}
trap cleanup 0 1 2 15

fail() {
    echo "test_cli_playback: $*" >&2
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

# --repeat N replays the whole scenario, including wire-level connect/disconnect.
"$padrig" play --scenario examples/press_a.jsonl --backend jsonl \
    --repeat 3 --quiet >"$tmp/repeat.jsonl"
[ "$(wc -l <"$tmp/repeat.jsonl" | tr -d ' ')" -eq 24 ] ||
    fail "repeat 3 jsonl line count"
[ "$(grep -c '"action":"gpd_connect"' "$tmp/repeat.jsonl")" -eq 3 ] ||
    fail "repeat 3 connect count"
[ "$(grep -c '"action":"gpd_disconnect"' "$tmp/repeat.jsonl")" -eq 3 ] ||
    fail "repeat 3 disconnect count"

# Timestamps continue across passes instead of restarting at zero.
"$padrig" play --scenario examples/press_a.jsonl --backend dump \
    --repeat 2 --quiet >"$tmp/repeat.dump"
[ "$(grep -c '] connect index=0$' "$tmp/repeat.dump")" -eq 2 ] ||
    fail "repeat 2 dump connect count"
grep -q '^\[  0.600s\] disconnect index=0' "$tmp/repeat.dump" ||
    fail "first pass disconnect timestamp"
grep -q '^\[  0.700s\] update  index=0 buttons=0x1000' "$tmp/repeat.dump" ||
    fail "second pass timestamps did not continue"
grep -q '^\[  1.200s\] disconnect index=0' "$tmp/repeat.dump" ||
    fail "second pass disconnect timestamp"

# Remapping is applied on every repeated pass.
"$padrig" play --scenario examples/press_a.jsonl --backend jsonl \
    --repeat 2 --remap 'A=B,B=A' --quiet >"$tmp/repeat_remap.jsonl"
[ "$(grep -c '"buttons":8192' "$tmp/repeat_remap.jsonl")" -eq 2 ] ||
    fail "repeat 2 remapped press count"

# Built-in demo supports repeat and reports the pass count.
"$padrig" demo --backend null --repeat 2 >"$tmp/demo.stdout" 2>"$tmp/demo.stderr"
grep -q 'played 16 events in 2 passes' "$tmp/demo.stderr" ||
    fail "demo repeat summary"

# Invalid repeat values and conflicting options.
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --repeat 0 --quiet
grep -q 'invalid --repeat' "$tmp/stderr" || fail "repeat 0 diagnostic"
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --repeat -1 --quiet
grep -q 'invalid --repeat' "$tmp/stderr" || fail "negative repeat diagnostic"
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --repeat abc --quiet
grep -q 'invalid --repeat' "$tmp/stderr" || fail "non-numeric repeat diagnostic"
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --repeat 2x --quiet
grep -q 'invalid --repeat' "$tmp/stderr" || fail "trailing repeat diagnostic"
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --repeat 2 --loop --quiet
grep -q 'use either --repeat N or --loop' "$tmp/stderr" ||
    fail "repeat/loop conflict diagnostic"
expect_rc 2 "$padrig" demo --backend null --repeat 2 --loop --quiet
grep -q 'use either --repeat N or --loop' "$tmp/stderr" ||
    fail "demo repeat/loop conflict diagnostic"

# Non-finite or non-positive speed values are rejected.
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --backend null --speed nan
grep -q 'invalid --speed' "$tmp/stderr" || fail "nan speed diagnostic"
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --backend null --speed inf
grep -q 'invalid --speed' "$tmp/stderr" || fail "infinite speed diagnostic"
expect_rc 2 "$padrig" demo --backend null --speed 0 --quiet
grep -q 'invalid --speed' "$tmp/stderr" || fail "zero speed diagnostic"

# A forgotten or empty option value is a usage error, not "unknown argument".
expect_rc 2 "$padrig" play --scenario
grep -q 'missing value for --scenario' "$tmp/stderr" || fail "missing value diagnostic"
expect_rc 2 "$padrig" play --scenario= --backend null --quiet
grep -q 'empty value for --scenario' "$tmp/stderr" || fail "empty value diagnostic"
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --backend= --quiet
grep -q 'empty value for --backend' "$tmp/stderr" || fail "empty backend diagnostic"
# The --opt=value form works for real values too, not just the empty-value errors.
expect_rc 0 "$padrig" play --scenario=examples/press_a.jsonl --backend=null --quiet

# --loop needs a scenario spanning at least a microsecond.
printf '{"t":0,"op":"connect","index":0}\n{"t":0,"op":"neutral"}\n' >"$tmp/zero.jsonl"
expect_rc 2 "$padrig" play --scenario "$tmp/zero.jsonl" --backend null --loop --quiet
grep -q 'spanning at least a microsecond' "$tmp/stderr" || fail "zero-duration loop diagnostic"
: >"$tmp/empty.jsonl"
expect_rc 2 "$padrig" play --scenario "$tmp/empty.jsonl" --backend null --loop --quiet
grep -q 'spanning at least a microsecond' "$tmp/stderr" || fail "empty-scenario loop diagnostic"
# A sub-microsecond span would busy-spin the pacing loop; reject it too.
printf '{"t":0,"op":"connect","index":0}\n{"t":1e-300,"op":"neutral"}\n' >"$tmp/tiny.jsonl"
expect_rc 2 "$padrig" play --scenario "$tmp/tiny.jsonl" --backend null --loop --quiet
grep -q 'spanning at least a microsecond' "$tmp/stderr" || fail "tiny-duration loop diagnostic"

# Unknown backend name is a usage error (2); a known name that cannot open is runtime (1).
expect_rc 2 "$padrig" play --scenario examples/press_a.jsonl --backend bogus --quiet
grep -q 'unknown backend' "$tmp/stderr" || fail "unknown backend diagnostic"
expect_rc 1 "$padrig" play --scenario examples/press_a.jsonl --backend inject:padrig_no_such_socket.sock --quiet
# Info commands reject stray arguments instead of silently ignoring them.
expect_rc 2 "$padrig" backends --bogus
expect_rc 2 "$padrig" doctor --bogus
expect_rc 2 "$padrig" version extra
expect_rc 2 "$padrig" help play

# --speed enables realtime pacing by itself (1.0 s at 10x takes about 0.1 s).
if command -v python3 >/dev/null 2>&1 && python3 -c 'pass' >/dev/null 2>&1; then
    cat >"$tmp/slow.jsonl" <<'EOF'
{"t":0.0,"op":"connect","index":0}
{"t":1.0,"op":"neutral"}
{"t":1.0,"op":"disconnect","index":0}
EOF
    python3 - "$padrig" "$tmp/slow.jsonl" <<'PY'
import subprocess
import sys
import time

start = time.monotonic()
subprocess.run(
    [sys.argv[1], "play", "--scenario", sys.argv[2], "--backend", "null",
     "--speed", "10", "--quiet"],
    check=True,
)
elapsed = time.monotonic() - start
if not (0.06 <= elapsed < 2.5):
    raise SystemExit(f"unexpected --speed pacing elapsed={elapsed:.3f}s")
PY
else
    echo "test_cli_playback: python3 unavailable, skipping --speed pacing check"
fi

# MSYS kill cannot signal native Windows processes; the POSIX CI jobs cover it.
case "$(uname -s)" in
MINGW*|MSYS*)
    echo "test_cli_playback: ok (signal checks skipped on Windows)"
    exit 0
    ;;
esac

# Ctrl-C stops an active loop cleanly with exit status 130 and no extra pass.
cat >"$tmp/long.jsonl" <<'EOF'
{"t":0,"op":"connect","index":0}
{"t":10,"op":"neutral"}
{"t":10,"op":"disconnect","index":0}
EOF
"$padrig" play --scenario "$tmp/long.jsonl" --backend jsonl --loop --realtime \
    --quiet >"$tmp/loop.jsonl" 2>"$tmp/loop.err" &
loop_pid=$!
seen=0
i=0
while [ "$i" -lt 100 ]; do
    if grep -q 'gpd_connect' "$tmp/loop.jsonl" 2>/dev/null; then
        seen=1
        break
    fi
    sleep 0.02
    i=$((i + 1))
done
if [ "$seen" -ne 1 ]; then
    kill -TERM "$loop_pid" 2>/dev/null || true
    wait "$loop_pid" 2>/dev/null || true
    fail "loop never emitted connect"
fi
kill -INT "$loop_pid"
set +e
wait "$loop_pid"
loop_rc=$?
set -e
[ "$loop_rc" -eq 130 ] || fail "expected exit 130 after SIGINT, got $loop_rc"
[ "$(grep -c 'gpd_connect' "$tmp/loop.jsonl")" -eq 1 ] ||
    fail "loop should have emitted one connect before interrupt"
grep -q 'gpd_disconnect' "$tmp/loop.jsonl" &&
    fail "loop reached future disconnect before interrupt"
[ ! -s "$tmp/loop.err" ] || fail "--quiet loop wrote to stderr"

# SIGTERM follows the same clean shutdown path with status 143.
"$padrig" play --scenario "$tmp/long.jsonl" --backend jsonl --loop --realtime \
    --quiet >"$tmp/loop_term.jsonl" 2>"$tmp/loop_term.err" &
term_pid=$!
seen=0
i=0
while [ "$i" -lt 100 ]; do
    if grep -q 'gpd_connect' "$tmp/loop_term.jsonl" 2>/dev/null; then
        seen=1
        break
    fi
    sleep 0.02
    i=$((i + 1))
done
if [ "$seen" -ne 1 ]; then
    kill -TERM "$term_pid" 2>/dev/null || true
    wait "$term_pid" 2>/dev/null || true
    fail "SIGTERM loop never emitted connect"
fi
kill -TERM "$term_pid"
set +e
wait "$term_pid"
term_rc=$?
set -e
[ "$term_rc" -eq 143 ] || fail "expected exit 143 after SIGTERM, got $term_rc"

echo "test_cli_playback: ok"
