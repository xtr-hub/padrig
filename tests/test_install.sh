#!/bin/sh
# Verify `make install` lays out headers, libpadrig.a, pkg-config metadata, and a
# working CLI, and that an external C program can link against the installed lib.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/padrig_install.XXXXXX")
trap 'rm -rf "$tmp"' 0 1 2 15
prefix="$tmp/prefix"

fail() {
    echo "test_install: $*" >&2
    exit 1
}

# Keep the build tree's default padrig.pc intact: installing to a temp prefix
# regenerates it with that prefix, so stash and restore it afterwards.
had_pc=0
if [ -f build/padrig.pc ]; then
    cp build/padrig.pc "$tmp/padrig.pc.saved"
    had_pc=1
fi
make -s install PREFIX="$prefix"
[ "$had_pc" -eq 0 ] || cp "$tmp/padrig.pc.saved" build/padrig.pc
[ -x "$prefix/bin/padrig" ] || fail "installed CLI missing"
[ -f "$prefix/lib/libpadrig.a" ] || fail "installed static library missing"
[ -f "$prefix/lib/pkgconfig/padrig.pc" ] || fail "installed pkg-config file missing"
for h in backend.h gamepad.h remap.h scenario.h padrig.h; do
    [ -f "$prefix/include/padrig/$h" ] || fail "installed header $h missing"
done
pc="$prefix/lib/pkgconfig/padrig.pc"
grep -q "^prefix=$prefix$" "$pc" || fail "pkg-config prefix mismatch"
grep -q '^Name: padrig$' "$pc" || fail "pkg-config name missing"
grep -q '^Version: 0.1.0$' "$pc" || fail "pkg-config version missing"
grep -q -- '-lpadrig' "$pc" || fail "pkg-config Libs missing -lpadrig"

libs="-pthread -lm"
case "$(uname -s)" in
    Darwin) libs="$libs -framework IOKit -framework CoreFoundation" ;;
esac
# Deliberately compile only against the installed include/lib tree.
# shellcheck disable=SC2086
cc -std=c99 -Wall -Wextra -I"$prefix/include" examples/embed_c.c \
    "$prefix/lib/libpadrig.a" $libs -o "$tmp/embed_c"
"$tmp/embed_c" examples/press_a.jsonl 'A=B,B=A' >"$tmp/wire.jsonl"
grep -q '"buttons":8192' "$tmp/wire.jsonl" || fail "embedded library output mismatch"
"$prefix/bin/padrig" expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl --quiet

echo "test_install: ok"
