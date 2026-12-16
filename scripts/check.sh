#!/bin/sh
# Build and run the test suite from any working directory.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
make clean
make
make test
make test-install
make test-packages
./scripts/check-examples.sh
echo "OK: build and tests passed"
