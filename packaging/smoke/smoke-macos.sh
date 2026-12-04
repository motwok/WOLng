#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Release smoke test (TST-6) as root: install the sender and relay packages from <dir>, check the version
# and the loaded LaunchDaemon, let the relay forward a packet sent with wolng to a local test socket,
# uninstall. Usage: smoke-macos.sh <dir> <version>
set -eu
dir=$(cd "$1" && pwd)
version=$2
port=47801
sink=47802
label=de.mo2000.wolng.relay

installer -pkg "$dir/wolng-$version-macos-arm64.pkg" -target /
installer -pkg "$dir/wolng-relay-$version-macos-arm64.pkg" -target /
test "$(wolng version)" = "wolng $version"
test "$(wolng-relay version)" = "wolng-relay $version"
test "$(stat -f %Lp "/Library/Application Support/WOLng")" = 700
launchctl print system/$label >/dev/null
launchctl bootout system/$label

wolng-relay key generate 1 >/dev/null
key=$(wolng-relay key show 1)
wolng-relay target grant 02:00:00:00:00:01 1
wolng-relay config set general listen $port
wolng-relay config set host mac 02:00:00:00:00:02
wolng-relay config set relay forward 127.0.0.1:$sink
# Protected and stripped: the relay checks the code, which covers the crypto library (RL-4, RL-5).
wolng-relay config set relay protect_mode include
wolng-relay config set relay protect 02:00:00:00:00:01
wolng-relay config set relay strip_password yes
# Shortest startup window (CHK-8.3): (2w+1)*30 s with w = 0.
wolng-relay config set general totp_window 0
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
wolng-relay run -log-level debug 2>"$log" &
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

# macOS packages have no uninstaller: remove the files and the receipts.
rm -f /Library/LaunchDaemons/$label.plist /usr/local/bin/wolng /usr/local/bin/wolng-relay
rm -rf /usr/local/lib/wolng
pkgutil --forget de.mo2000.wolng >/dev/null
pkgutil --forget $label >/dev/null
test ! -e /usr/local/bin/wolng-relay
echo "smoke test ok"
