#!/usr/bin/env python3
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
