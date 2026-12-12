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

"""Checks tests/vectors/action_codes.csv against an independent reference (Python hmac, spec OTP-1).

With --generate, writes the file instead."""
import hashlib
import hmac
import struct
import sys
from pathlib import Path

PATH = Path(__file__).resolve().parent.parent / "tests" / "vectors" / "action_codes.csv"
KEYS = ["3132333435363738393031323334353637383930", "00112233445566778899aabbccddeeff00112233",
        "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"]
STEPS = [0, 1, 59 // 30, 1111111109 // 30, 1234567890 // 30, 2000000000 // 30, 20000000000 // 30, 0x00FFFFFFFFFFFFFF]


def code(key_hex: str, step: int, action: int) -> int:
    counter = step ^ (action << 56)
    digest = hmac.new(bytes.fromhex(key_hex), struct.pack(">Q", counter), hashlib.sha1).digest()
    offset = digest[19] & 0x0F
    binary = struct.unpack(">I", digest[offset:offset + 4])[0] & 0x7FFFFFFF
    return binary % 1000000


def main() -> int:
    if "--generate" in sys.argv:
        lines = ["# key_hex,step,action,code"]
        for key in KEYS:
            for step in STEPS:
                for action in range(7):
                    lines.append(f"{key},{step},{action},{code(key, step, action)}")
        PATH.write_text("\n".join(lines) + "\n", encoding="ascii")
        return 0
    bad = 0
    for line in PATH.read_text(encoding="ascii").splitlines():
        if not line or line.startswith("#"):
            continue
        key, step, action, expected = line.split(",")
        if code(key, int(step), int(action)) != int(expected):
            print(f"mismatch: {line}")
            bad += 1
    print("action vectors ok" if bad == 0 else f"{bad} mismatches")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
