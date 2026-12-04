#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Release smoke test (TST-6) as root: install the packages from <dir>, check the version, let wolngd
# forward a packet sent with wolng to a local test socket, uninstall. Usage: smoke-linux.sh <dir> <version>
set -eu
dir=$(cd "$1" && pwd)
version=$2
port=47801
sink=47802
if command -v apt-get >/dev/null; then
    apt-get install -y "$dir"/wolng-common_*.deb "$dir"/wolng_*.deb "$dir"/wolngd_*.deb >/dev/null
else
    dnf install -y "$dir"/wolng-common-*.rpm "$dir"/wolng-[0-9]*.rpm "$dir"/wolngd-*.rpm >/dev/null
fi
test "$(wolng version)" = "wolng $version"
test "$(wolngd version)" = "wolngd $version"
test "$(stat -c %a /etc/wolng)" = 700
# Type=notify: active only after READY=1 (TST-2). Containers without systemd skip this.
if [ -d /run/systemd/system ]; then
    systemctl start wolngd
    systemctl is-active --quiet wolngd
    systemctl stop wolngd
fi

wolngd key generate 1 >/dev/null
key=$(wolngd key show 1)
wolngd target grant 02:00:00:00:00:01 1
wolngd config set general listen $port
wolngd config set host mac 02:00:00:00:00:02
wolngd config set relay forward 127.0.0.1:$sink
# Protected and stripped: the relay checks the code, which covers the crypto library (RL-4, RL-5).
wolngd config set relay protect_mode include
wolngd config set relay protect 02:00:00:00:00:01
wolngd config set relay strip_password yes
# Shortest startup window (CHK-8.3): (2w+1)*30 s with w = 0.
wolngd config set general totp_window 0
wolng key set 1 "$key"

log=$(mktemp)
got=$(mktemp)
python3 -c "
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('127.0.0.1', $sink))
s.settimeout(60)
data, _ = s.recvfrom(512)
open(sys.argv[1], 'w').write(str(len(data)))
" "$got" &
sinkpid=$!
wolngd run -log-level debug 2>"$log" &
relay=$!
sleep 32
wolng 02:00:00:00:00:01 127.0.0.1:$port -keyid 1
wait $sinkpid || true
kill $relay
wait $relay || true
cat "$log"
grep -q "forwarded" "$log"
grep -q "verified=yes" "$log"
test "$(cat "$got")" = 102

if command -v apt-get >/dev/null; then
    apt-get purge -y wolngd wolng wolng-common >/dev/null
else
    dnf remove -y wolngd wolng wolng-common >/dev/null
fi
test ! -e /usr/bin/wolngd && test ! -e /usr/bin/wolng
echo "smoke test ok"
