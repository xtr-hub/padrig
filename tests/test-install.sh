#!/bin/sh
# Verify `make install` lays out headers, libpadrig.a, pkg-config metadata, and a
# working CLI, and that an external C program can link against the installed lib.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/padrig_install.XXXXXX")
case "$(uname -s)" in
MINGW*|MSYS*)
    # MSYS rewrites POSIX-looking argv for native make; keep make vars verbatim.
    export MSYS2_ARG_CONV_EXCL="DESTDIR;PREFIX"
    ;;
esac
prefix="$tmp/prefix"
had_pc=0

restore_pc() {
    if [ "$had_pc" -eq 1 ]; then
        cp "$tmp/padrig.pc.saved" build/padrig.pc
    else
        rm -f build/padrig.pc
    fi
}
cleanup() {
    restore_pc
    rm -rf "$tmp"
}
trap cleanup 0 1 2 15

fail() {
    echo "test_install: $*" >&2
    exit 1
}

# Installing to a temp prefix regenerates build/padrig.pc with that prefix.
if [ -f build/padrig.pc ]; then
    cp build/padrig.pc "$tmp/padrig.pc.saved"
    had_pc=1
fi
make -s install PREFIX="$prefix"
stage="$tmp/stage"
make -s install DESTDIR="$stage" PREFIX=/usr/local
[ -x "$stage/usr/local/bin/padrig" ] || fail "DESTDIR install missed CLI"
[ -f "$stage/usr/local/lib/libpadrig.a" ] || fail "DESTDIR install missed library"
[ -f "$stage/usr/local/include/padrig/padrig.h" ] || fail "DESTDIR install missed headers"
[ -f "$stage/usr/local/lib/pkgconfig/padrig.pc" ] || fail "DESTDIR install missed pkg-config"
restore_pc
had_pc=0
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

if command -v pkg-config >/dev/null 2>&1 && pkg-config --version >/dev/null 2>&1; then
    PKG_CONFIG_PATH="$prefix/lib/pkgconfig" pkg-config --exists padrig ||
        fail "pkg-config cannot find installed padrig.pc"
    cflags=$(PKG_CONFIG_PATH="$prefix/lib/pkgconfig" pkg-config --cflags padrig)
    pc_libs=$(PKG_CONFIG_PATH="$prefix/lib/pkgconfig" pkg-config --libs padrig)
    # shellcheck disable=SC2086
    "${CC:-cc}" -std=c99 -Wall -Wextra $cflags examples/embed_c.c $pc_libs \
        -o "$tmp/embed_c_pc"
    "$tmp/embed_c_pc" examples/press_a.jsonl 'A=B,B=A' >"$tmp/wire_pc.jsonl"
    grep -q '"buttons":8192' "$tmp/wire_pc.jsonl" ||
        fail "pkg-config-linked example output mismatch"
else
    libs="-pthread -lm"
    case "$(uname -s)" in
        Darwin) libs="$libs -framework IOKit -framework CoreFoundation" ;;
        MINGW*|MSYS*) libs="-lws2_32 -lwinmm -lsetupapi -lm" ;;
    esac
    # Deliberately compile only against the installed include/lib tree.
    # shellcheck disable=SC2086
    "${CC:-cc}" -std=c99 -Wall -Wextra -I"$prefix/include" examples/embed_c.c \
        "$prefix/lib/libpadrig.a" $libs -o "$tmp/embed_c"
    "$tmp/embed_c" examples/press_a.jsonl 'A=B,B=A' >"$tmp/wire.jsonl"
    grep -q '"buttons":8192' "$tmp/wire.jsonl" || fail "embedded library output mismatch"
fi
"$prefix/bin/padrig" expect --scenario examples/gate_matrix.jsonl \
    --expected tests/golden/gate_matrix.wire.jsonl --quiet

echo "test_install: ok"
