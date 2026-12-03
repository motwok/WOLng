#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds one .pkg per program (PKG-3) from a configured and built release tree.
# Usage: build-macos.sh <build dir> <version> <out dir>
set -eu
build=$(cd "$1" && pwd)
version=$2
mkdir -p "$3"
out=$(cd "$3" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

for program in wolng wolng-vmd wolng-relay wolng-hostd; do
    root="$work/$program/root"
    scripts="$work/$program/scripts"
    mkdir -p "$root" "$scripts"
    cmake --install "$build" --component "$program" --prefix "$root/usr/local"
    cmake --install "$build" --component wolng-common --prefix "$root/usr/local"
    identifier=de.mo2000.wolng
    if [ "$program" != wolng ]; then
        label="de.mo2000.wolng.${program#wolng-}"
        identifier=$label
        mkdir -p "$root/Library/LaunchDaemons"
        sed -e "s/@LABEL@/$label/g" -e "s/@PROGRAM@/$program/g" "$here/launchd.plist.in" \
            >"$root/Library/LaunchDaemons/$label.plist"
        sed -e "s/@LABEL@/$label/g" "$here/postinstall.in" >"$scripts/postinstall"
        chmod 0755 "$scripts/postinstall"
        set -- --scripts "$scripts"
    else
        set --
    fi
    pkgbuild --root "$root" --identifier "$identifier" --version "$version" --install-location / "$@" \
        "$out/$program-$version-macos-arm64.pkg"
done
