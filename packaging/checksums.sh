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

# Writes SHA256SUMS for all release files in <dir> (PKG-4). Usage: checksums.sh <dir>
set -eu
cd "$1"
rm -f SHA256SUMS
files=$(ls | grep -E '\.(msi|zip|deb|rpm|pkg)$')
if command -v sha256sum >/dev/null; then
    sha256sum $files >SHA256SUMS
else
    shasum -a 256 $files >SHA256SUMS
fi
cat SHA256SUMS
