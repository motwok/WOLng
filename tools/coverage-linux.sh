#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds the Linux coverage preset, runs all tests and writes build/coverage-linux.xml.
set -eu
cd "$(dirname "$0")/.."
preset=linux-x64-coverage
cmake --preset "$preset" >/dev/null
cmake --build --preset "$preset"
find "build/$preset" -name '*.gcda' -delete
ctest --test-dir "build/$preset" --output-on-failure
gcovr --root . --filter 'src/' --exclude-lines-by-pattern '.*// coverage: excluded - .*' \
  --cobertura build/coverage-linux.xml --print-summary "build/$preset" >/dev/null
echo "wrote build/coverage-linux.xml"
