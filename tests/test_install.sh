#!/bin/sh
# Verify `make install` lays out headers, libvpad.a, pkg-config metadata, and a
# working CLI, and that an external C program can link against the installed lib.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vpad_install.XXXXXX")
trap 'rm -rf "$tmp"' 0 1 2 15
prefix="$tmp/prefix"

fail() {
    echo "test_install: $*" >&2
    exit 1
}

# Keep the build tree's default vpad.pc intact: installing to a temp prefix
# regenerates it with that prefix, so stash and restore it afterwards.
had_pc=0
if [ -f build/vpad.pc ]; then
    cp build/vpad.pc "$tmp/vpad.pc.saved"
    had_pc=1
fi
make -s install PREFIX="$prefix"
[ "$had_pc" -eq 0 ] || cp "$tmp/vpad.pc.saved" build/vpad.pc
[ -x "$prefix/bin/vpad" ] || fail "installed CLI missing"
[ -f "$prefix/lib/libvpad.a" ] || fail "installed static library missing"
[ -f "$prefix/lib/pkgconfig/vpad.pc" ] || fail "installed pkg-config file missing"
for h in backend.h gamepad.h remap.h scenario.h vpad.h; do
    [ -f "$prefix/include/vpad/$h" ] || fail "installed header $h missing"
done
pc="$prefix/lib/pkgconfig/vpad.pc"
grep -q "^prefix=$prefix$" "$pc" || fail "pkg-config prefix mismatch"
grep -q '^Name: vpad$' "$pc" || fail "pkg-config name missing"
grep -q '^Version: 0.1.0$' "$pc" || fail "pkg-config version missing"
grep -q -- '-lvpad' "$pc" || fail "pkg-config Libs missing -lvpad"

libs="-pthread -lm"
case "$(uname -s)" in
    Darwin) libs="$libs -framework IOKit -framework CoreFoundation" ;;
esac
# Deliberately compile only against the installed include/lib tree.
# shellcheck disable=SC2086
cc -std=c99 -Wall -Wextra -I"$prefix/include" examples/embed_c.c \
    "$prefix/lib/libvpad.a" $libs -o "$tmp/embed_c"
"$tmp/embed_c" examples/press_a.jsonl 'A=B,B=A' >"$tmp/wire.jsonl"
grep -q '"buttons":8192' "$tmp/wire.jsonl" || fail "embedded library output mismatch"
"$prefix/bin/vpad" expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl --quiet

echo "test_install: ok"
