#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds the sender package and the service product package with one choice per module (PKG-3) from a
# configured and built release tree. Usage: build-macos.sh <build dir> <version> <out dir>
set -eu
build=$(cd "$1" && pwd)
version=$2
mkdir -p "$3"
out=$(cd "$3" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
label=de.mo2000.wolng.wolngd

# component <name> <identifier> <postinstall or empty> <cmake components...>
component() {
    name=$1 identifier=$2 postinstall=$3
    shift 3
    root="$work/$name/root"
    scripts="$work/$name/scripts"
    mkdir -p "$root" "$scripts"
    for c in "$@"; do
        cmake --install "$build" --component "$c" --prefix "$root/usr/local"
    done
    set --
    if [ -n "$postinstall" ]; then
        sed -e "s/@LABEL@/$label/g" "$here/$postinstall" >"$scripts/postinstall"
        chmod 0755 "$scripts/postinstall"
        set -- --scripts "$scripts"
    fi
    if [ "$name" = wolngd ]; then
        mkdir -p "$root/Library/LaunchDaemons"
        sed -e "s/@LABEL@/$label/g" -e "s/@PROGRAM@/wolngd/g" "$here/launchd.plist.in" \
            >"$root/Library/LaunchDaemons/$label.plist"
    fi
    pkgbuild --root "$root" --identifier "$identifier" --version "$version" --install-location / "$@" \
        "$work/$name.pkg"
}

component wolng de.mo2000.wolng "" wolng wolng-common
mv "$work/wolng.pkg" "$out/wolng-$version-macos-arm64.pkg"

component wolngd "$label" postinstall.in wolngd wolng-common
modules=""
for binary in "$build"/src/modules/libwolng-*.dylib; do
    module=$(basename "$binary" .dylib)
    module=${module#libwolng-}
    component "wolng-$module" "$label.$module" module-postinstall.in "wolng-$module"
    modules="$modules $module"
done

# Distribution: the core always, the modules as choices; Docker modules preselected if Docker is there.
{
    cat <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>WOLng service</title>
  <options customize="allow" require-scripts="false" hostArchitectures="arm64"/>
  <domains enable_localSystem="true"/>
  <script>
function has_docker() {
  return system.files.fileExistsAtPath('/Applications/Docker.app') || system.files.fileExistsAtPath('/var/run/docker.sock');
}
  </script>
  <choices-outline>
    <line choice="core"/>
XML
    for m in $modules; do echo "    <line choice=\"$m\"/>"; done
    cat <<XML
  </choices-outline>
  <choice id="core" title="WOLng service" description="wolngd with the modules host and command." enabled="false">
    <pkg-ref id="$label"/>
  </choice>
  <pkg-ref id="$label" version="$version">wolngd.pkg</pkg-ref>
XML
    for m in $modules; do
        selected=false
        case $m in docker-*) selected="has_docker()" ;; esac
        cat <<XML
  <choice id="$m" title="$m" start_selected="$selected">
    <pkg-ref id="$label.$m"/>
  </choice>
  <pkg-ref id="$label.$m" version="$version">wolng-$m.pkg</pkg-ref>
XML
    done
    echo "</installer-gui-script>"
} >"$work/distribution.xml"
productbuild --distribution "$work/distribution.xml" --package-path "$work" "$out/wolngd-$version-macos-arm64.pkg"
