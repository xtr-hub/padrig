#!/bin/sh
# Build/install the Python and Node bindings as packages and run a smoke test
# from the installed copies (not from this checkout's source tree).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/padrig_packages.XXXXXX")
case "$(uname -s)" in
MINGW*|MSYS*)
    # Native Python/Node read env vars verbatim; MSYS only converts argv.
    ROOT=$(pwd -W)
    tmp=$(cygpath -m "$tmp")
    ;;
esac
trap 'rm -rf "$tmp"' 0 1 2 15

fail() {
    echo "test_packages: $*" >&2
    exit 1
}

[ -x "$ROOT/build/padrig" ] || fail "build/padrig missing (run make first)"
expected_version=$("$ROOT/build/padrig" version)
expected_bare=${expected_version#padrig }

if command -v python3 >/dev/null 2>&1 && python3 -m pip --version >/dev/null 2>&1; then
    build_flags=""
    if python3 -c 'import setuptools, wheel' >/dev/null 2>&1; then
        build_flags="--no-build-isolation"
    fi
    if python3 -c 'import build' >/dev/null 2>&1; then
        # Mirror publish.yml: build sdist+wheel, then install the sdist so a
        # MANIFEST gap that breaks the published artifact fails here first.
        python3 -m build --outdir "$tmp/dist" ./bindings/python >/dev/null
        sdist=$(ls "$tmp/dist"/*.tar.gz 2>/dev/null | head -n 1)
        [ -n "$sdist" ] || fail "python -m build produced no sdist"
        # shellcheck disable=SC2086
        python3 -m pip install --quiet --disable-pip-version-check --no-deps \
            $build_flags --target "$tmp/py" "$sdist"
    else
        # shellcheck disable=SC2086
        python3 -m pip install --quiet --disable-pip-version-check --no-deps \
            $build_flags --target "$tmp/py" ./bindings/python
    fi
    PYTHONPATH="$tmp/py" PADRIG_BIN="$ROOT/build/padrig" \
        EXPECTED_VERSION="$expected_version" EXPECTED_BARE="$expected_bare" python3 - <<'PY'
import importlib.metadata
import os
import padrig

assert padrig.version() == os.environ["EXPECTED_VERSION"], padrig.version()
# Pin the installed metadata too, so setup.cfg/__version__ drift fails here.
assert padrig.__version__ == os.environ["EXPECTED_BARE"], padrig.__version__
assert importlib.metadata.version("padrig") == os.environ["EXPECTED_BARE"]
assert padrig.validate("examples/press_a.jsonl").ok
mapped = padrig.play("examples/press_a.jsonl", backend="jsonl", remap="A=B,B=A")
assert '"buttons":8192' in mapped.stdout
PY
    echo "test_packages: python wheel/install ok"
else
    echo "test_packages: python3/pip not found, skipping Python package check"
fi

if command -v npm >/dev/null 2>&1 && command -v node >/dev/null 2>&1; then
    tgz_name=$(cd bindings/node && npm pack --silent --pack-destination "$tmp")
    tgz="$tmp/$tgz_name"
    [ -f "$tgz" ] || fail "npm pack did not create $tgz"
    npm install --silent --ignore-scripts --no-audit --no-fund \
        --prefix "$tmp/node_app" "$tgz"
    NODE_PATH="$tmp/node_app/node_modules" PADRIG_BIN="$ROOT/build/padrig" \
        EXPECTED_VERSION="$expected_version" EXPECTED_BARE="$expected_bare" node - <<'JS'
const padrig = require("padrig");
if (padrig.version() !== process.env.EXPECTED_VERSION) {
  throw new Error("unexpected version: " + padrig.version());
}
// Pin the installed metadata too, so package.json drift fails here.
const meta = require("padrig/package.json").version;
if (meta !== process.env.EXPECTED_BARE) throw new Error("metadata version: " + meta);
const r = padrig.play("examples/press_a.jsonl", { backend: "jsonl", remap: "A=B,B=A" });
if (!r.stdout.includes('"buttons":8192')) throw new Error("remap output missing");
JS
    echo "test_packages: node tarball/install ok"
else
    echo "test_packages: npm/node not found, skipping Node package check"
fi

echo "test_packages: ok"
