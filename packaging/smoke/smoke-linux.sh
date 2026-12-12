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

# Release smoke test (TST-6) as root: install the packages from <dir>, check the version, let wolngd with the
# module relay forward a packet sent with wolng to a local test socket, uninstall.
# Usage: smoke-linux.sh <dir> <version>
set -eu
dir=$(cd "$1" && pwd)
version=$2
port=47801
sink=47802
install() {
    if command -v apt-get >/dev/null; then
        apt-get install -y "$@" >/dev/null
    else
        dnf install -y "$@" >/dev/null
    fi
}
if command -v apt-get >/dev/null; then
    install "$dir"/wolng-common_*.deb "$dir"/wolng_*.deb "$dir"/wolngd_*.deb
    relay_package=$(ls "$dir"/wolng-relay_*.deb)
else
    install "$dir"/wolng-common-*.rpm "$dir"/wolng-[0-9]*.rpm "$dir"/wolngd-[0-9]*.rpm
    relay_package=$(ls "$dir"/wolng-relay-*.rpm)
fi
test "$(wolng version)" = "wolng $version"
test "$(wolngd version)" = "wolngd $version"
test "$(stat -c %a /etc/wolng)" = 700
# Type=notify: active only after READY=1 (TST-2). Containers without systemd skip this.
if [ -d /run/systemd/system ]; then
    systemctl start wolngd
    systemctl is-active --quiet wolngd
    before=$(systemctl show -p MainPID --value wolngd)
    install "$relay_package"
    # Installing a module restarts the running service (LOAD-4).
    test "$(systemctl show -p MainPID --value wolngd)" != "$before"
    systemctl is-active --quiet wolngd
    systemctl stop wolngd
else
    install "$relay_package"
fi
wolngd module list | grep -qxF "$(printf 'relay\t%s\t0\tloaded' "$version")"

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
    apt-get purge -y wolng-relay wolngd wolng wolng-common >/dev/null
else
    dnf remove -y wolng-relay wolngd wolng wolng-common >/dev/null
fi
test ! -e /usr/bin/wolngd && test ! -e /usr/bin/wolng && test ! -e /usr/lib/wolng/modules/libwolng-relay.so
echo "smoke test ok"
