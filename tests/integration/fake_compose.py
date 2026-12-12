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

"""Compose CLI stand-in (TST-3a, runners without Docker): answers version and config, logs every call.

Usage: fake_compose.py <log file> <Compose arguments>
"""
import json
import os
import sys

log, args = sys.argv[1], sys.argv[2:]
with open(log, "a", encoding="utf-8") as f:
    f.write(os.environ.get("DOCKER_HOST", "") + " " + " ".join(args) + "\n")
if args[:2] == ["version", "--short"]:
    print("2.29.0")
elif "config" in args:
    labels = {"de.mo2000.wolng.stack.mac": "02:42:00:00:00:10"}
    print(json.dumps({"name": "demo", "services": {"app": {"labels": labels}, "db": {}}}))
