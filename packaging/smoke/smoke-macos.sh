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

# Release smoke test (TST-6) as root: install the sender package and the service package with the
# module relay from <dir>, check the version, the loaded LaunchDaemon and its restart after a change of the
# modules (LOAD-4), let the relay forward a packet sent with wolng to a local test socket,
# uninstall. Usage: smoke-macos.sh <dir> <version>
set -eu
dir=$(cd "$1" && pwd)
version=$2
port=47801
sink=47802
label=de.mo2000.wolng.wolngd

installer -pkg "$dir/wolng-$version-macos-arm64.pkg" -target /
service_pkg="$dir/wolngd-$version-macos-arm64.pkg"
# choose <module>: choice changes that select the module (PKG-3).
choose() {
    cat >"$choices" <<XML
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><array><dict>
<key>choiceIdentifier</key><string>$1</string>
<key>choiceAttribute</key><string>selected</string>
<key>attributeSetting</key><integer>1</integer>
</dict></array></plist>
XML
}
service_pid() {
    launchctl print system/$label | awk '/^\tpid = / { print $3 }'
}
choices=$(mktemp)
choose relay
installer -pkg "$service_pkg" -applyChoiceChangesXML "$choices" -target /
test "$(wolng version)" = "wolng $version"
test "$(wolngd version)" = "wolngd $version"
test "$(stat -f %Lp "/Library/Application Support/WOLng")" = 700
launchctl print system/$label >/dev/null
test -f /usr/local/lib/wolng/modules/libwolng-relay.dylib
wolngd module list | grep -qxF "$(printf 'relay\t%s\t0\tloaded' "$version")"
sleep 2
before=$(service_pid)
choose docker-container
installer -pkg "$service_pkg" -applyChoiceChangesXML "$choices" -target /
test -f /usr/local/lib/wolng/modules/libwolng-docker-container.dylib
sleep 2
after=$(service_pid)
test -n "$after" && test "$after" != "$before"
launchctl bootout system/$label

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

# macOS packages have no uninstaller: remove the files and the receipts.
rm -f /Library/LaunchDaemons/$label.plist /usr/local/bin/wolng /usr/local/bin/wolngd
rm -rf /usr/local/lib/wolng
pkgutil --pkgs | grep '^de\.mo2000\.wolng' | while read -r receipt; do pkgutil --forget "$receipt" >/dev/null; done
test ! -e /usr/local/bin/wolngd
echo "smoke test ok"
