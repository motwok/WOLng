#!/usr/bin/env python3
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

"""Fails when the committed test VM run is older than the code under src/ (spec TST-4, TST-5).

tests/coverage-data/vm.fingerprint.json holds the git blob id of every file under src/ as it was
during the run. Any file changed, added or removed since means the run has to be done again.
With --base <commit>, a change that does not touch src/ passes.

Usage: check_vm_coverage.py [--base <commit>]
"""
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FINGERPRINT = ROOT / "tests" / "coverage-data" / "vm.fingerprint.json"


def git(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)


def main(argv: list[str]) -> int:
    if argv[:1] == ["--base"] and len(argv) == 2:
        if git("diff", "--quiet", argv[1], "HEAD", "--", "src").returncode == 0:
            print("This change does not touch src/; no test VM run needed.")
            return 0
    elif argv:
        print(__doc__)
        return 2
    if not FINGERPRINT.exists():
        print("No test VM run is recorded (tests/coverage-data/vm.fingerprint.json).")
        return 1
    run = json.loads(FINGERPRINT.read_text(encoding="utf-8"))
    tree = {}
    for line in git("ls-tree", "-r", "HEAD", "--", "src").stdout.splitlines():
        meta, path = line.split("\t", 1)
        tree[path] = meta.split()[2]
    changed = sorted(p for p in tree if p in run and run[p] != tree[p])
    added = sorted(p for p in tree if p not in run)
    removed = sorted(p for p in run if p not in tree)
    if not (changed or added or removed):
        print(f"The test VM run matches all {len(tree)} files under src/.")
        return 0
    print("The test VM run is older than the code. Changed since the run:")
    for p in changed:
        print(f"  {p} (changed)")
    for p in added:
        print(f"  {p} (new)")
    for p in removed:
        print(f"  {p} (removed)")
    print("Run the test VM again and commit tests/coverage-data.")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
