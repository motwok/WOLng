#!/bin/sh
# Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published
# by the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Builds a coverage preset, runs all tests and writes a Cobertura report.
# Usage: coverage-posix.sh [preset] [report]; GCOV names the gcov tool (macOS: "xcrun llvm-cov gcov").
set -eu
cd "$(dirname "$0")/.."
preset=${1:-linux-x64-coverage}
report=${2:-build/coverage-linux.xml}
cmake --preset "$preset" >/dev/null
cmake --build --preset "$preset" -- -k 0
find "build/$preset" -name '*.gcda' -delete
ctest --test-dir "build/$preset" --output-on-failure --timeout 900
gcovr --root . --filter 'src/' --exclude-lines-by-pattern '.*// coverage: excluded - .*' \
  --gcov-executable "${GCOV:-gcov}" --cobertura "$report" --print-summary "build/$preset" >/dev/null
echo "wrote $report"
