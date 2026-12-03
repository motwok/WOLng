#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Docker Engine stand-in on a Unix socket with recorded responses (TST-3a, runners without Docker).

Usage: fake_docker.py <socket> <dir with *.http>. POST /quit ends it.
"""
import os
import socket
import sys

path, data = sys.argv[1], sys.argv[2]


def recorded(name: str) -> bytes:
    with open(os.path.join(data, name + ".http"), "rb") as f:
        return f.read()


def response(method: str, target: str) -> bytes | None:
    if target == "/quit":
        return None
    if method == "GET" and target.endswith("/version"):
        return recorded("version")
    if method == "GET" and "/containers/json" in target:
        return recorded("containers")
    if method == "POST" and "/restart" in target:
        return recorded("restart")
    if method == "POST" and target.endswith("/start"):
        return recorded("start_running")
    return recorded("missing")


if os.path.exists(path):
    os.unlink(path)
server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
server.bind(path)
server.listen(8)
server.settimeout(120)
with open(path + ".log", "a", encoding="ascii") as log:
    while True:
        conn, _ = server.accept()
        with conn:
            request = b""
            while b"\r\n\r\n" not in request:
                chunk = conn.recv(4096)
                if not chunk:
                    break
                request += chunk
            method, target = request.split(b" ", 2)[:2]
            log.write(f"{method.decode()} {target.decode()}\n")
            log.flush()
            answer = response(method.decode(), target.decode())
            if answer is None:
                conn.sendall(b"HTTP/1.1 204 No Content\r\n\r\n")
                break
            conn.sendall(answer)
server.close()
os.unlink(path)
