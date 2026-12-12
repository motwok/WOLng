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

"""Merges Cobertura reports of several platforms per file and line (spec TST-5).

A line counts as covered if any report covers it. Lines marked with
"// coverage: excluded - <reason>" are left out and listed. Lines that hold only closing braces
are not code (compilers attribute epilogues and exception cleanup of return values to them).
The covered lines of the test VM run (tests/coverage-data/vm.cobertura.xml, spec TST-4) count too,
except for files changed since that run (tests/coverage-data/vm.fingerprint.json).
Exit code 1 below 100 %.

Every .cpp file under src/ must appear in at least one report; --not-measured <prefix> names
directories that this run cannot measure (e.g. src/platform/macos/ without a Mac).

Usage: coverage_merge.py [--out merged.xml] [--not-measured <prefix>]... report.xml...
"""
import json
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MARKER = re.compile(r"//\s*coverage: excluded - (.+)$")
BRACES = re.compile(r"^\s*[})\]]+;?\s*(//.*)?$")


def normalize(filename: str, source_roots: list[str]) -> str | None:
    """Repository-relative path with forward slashes, only for files under src/."""
    name = filename.replace("\\", "/")
    candidates = [name] + [r.replace("\\", "/").rstrip("/") + "/" + name for r in source_roots]
    for c in candidates:
        m = re.search(r"(?:^|/)(src/.+)$", c)
        if m:
            return m.group(1)
    return None


def read_report(path: Path, lines: dict[str, dict[int, bool]]) -> None:
    tree = ET.parse(path)
    roots = [s.text or "" for s in tree.iter("source")]
    for cls in tree.iter("class"):
        rel = normalize(cls.get("filename", ""), roots)
        if rel is None:
            continue
        file_lines = lines.setdefault(rel, {})
        for line in cls.iter("line"):
            number = int(line.get("number"))
            hit = int(line.get("hits", "0")) > 0
            file_lines[number] = file_lines.get(number, False) or hit


def read_vm_report(lines: dict[str, dict[int, bool]]) -> list[str]:
    """Adds the hits of the test VM run for the files unchanged since; returns the changed ones."""
    data = ROOT / "tests" / "coverage-data"
    report = data / "vm.cobertura.xml"
    if not report.exists():
        return []
    run = json.loads((data / "vm.fingerprint.json").read_text(encoding="utf-8"))
    names = sorted(run)
    present = [n for n in names if (ROOT / n).exists()]
    ids = subprocess.run(["git", "-C", str(ROOT), "hash-object", "--", *present], check=True,
                         capture_output=True, text=True).stdout.split()
    now = dict(zip(present, ids))
    changed = [n for n in names if now.get(n) != run[n]]
    for cls in ET.parse(report).iter("class"):
        rel = cls.get("filename", "")
        if rel in changed or rel not in now:
            continue
        file_lines = lines.setdefault(rel, {})
        for line in cls.iter("line"):
            if int(line.get("hits", "0")) > 0:
                file_lines[int(line.get("number"))] = True
    return changed


def main(argv: list[str]) -> int:
    out = None
    reports = []
    not_measured: list[str] = []
    it = iter(argv)
    for arg in it:
        if arg == "--out":
            out = next(it)
        elif arg == "--not-measured":
            not_measured.append(next(it))
        else:
            reports.append(Path(arg))
    if not reports:
        print(__doc__)
        return 2

    lines: dict[str, dict[int, bool]] = {}
    for r in reports:
        read_report(r, lines)
    for name in read_vm_report(lines):
        print(f"vm run    left out for {name} (changed since; run the test VM again)")

    total = covered = 0
    missing: list[str] = []
    excluded: list[str] = []
    for rel in sorted(lines):
        source = (ROOT / rel).read_text(encoding="utf-8").splitlines()
        for number, hit in sorted(lines[rel].items()):
            text = source[number - 1] if number <= len(source) else ""
            if BRACES.match(text):
                continue
            m = MARKER.search(text)
            if m:
                excluded.append(f"{rel}:{number}: {m.group(1).strip()}")
                continue
            total += 1
            if hit:
                covered += 1
            else:
                missing.append(f"{rel}:{number}: {text.strip()}")

    unmeasured = []
    for source in sorted((ROOT / "src").rglob("*.cpp")):
        rel = source.relative_to(ROOT).as_posix()
        if rel not in lines and not any(rel.startswith(p) for p in not_measured):
            unmeasured.append(rel)
    for u in unmeasured:
        print(f"not measured {u}")

    percent = 100.0 if total == 0 else 100.0 * covered / total
    for e in excluded:
        print(f"excluded  {e}")
    for m in missing:
        print(f"uncovered {m}")
    print(f"line coverage: {covered}/{total} = {percent:.2f} % ({len(excluded)} excluded lines)")

    if out:
        root = ET.Element("coverage", {"line-rate": f"{percent / 100:.4f}", "version": "wolng-merge"})
        classes = ET.SubElement(ET.SubElement(ET.SubElement(root, "packages"), "package", {"name": "wolng"}),
                                "classes")
        for rel in sorted(lines):
            cls = ET.SubElement(classes, "class", {"name": rel, "filename": rel})
            lines_el = ET.SubElement(cls, "lines")
            for number, hit in sorted(lines[rel].items()):
                ET.SubElement(lines_el, "line", {"number": str(number), "hits": "1" if hit else "0"})
        ET.ElementTree(root).write(out, encoding="utf-8", xml_declaration=True)

    return 0 if covered == total and not unmeasured else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
