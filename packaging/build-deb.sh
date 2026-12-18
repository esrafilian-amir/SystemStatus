#!/bin/bash
# Builds the Debian package.
# Usage: packaging/build-deb.sh <systemstatus binary> <deb version> <output.deb>
#   e.g. packaging/build-deb.sh app/build/systemstatus 1.0+20270101 systemstatus_amd64.deb
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")/.."

BIN=${1:?usage: build-deb.sh <systemstatus binary> <version> <output.deb>}
DEBVER=${2:?missing version}
OUT=${3:?missing output file}
APPVER=$(head -n1 VERSION)

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
chmod 755 "$root"

install -d "$root/usr/bin" "$root/usr/share/applications" "$root/usr/share/doc/systemstatus" "$root/DEBIAN"
install -m 755 "$BIN" "$root/usr/bin/systemstatus"
sed "s/^VERSION=.*/VERSION=$APPVER/" systemstatus-tui > "$root/usr/bin/systemstatus-tui"; chmod 755 "$root/usr/bin/systemstatus-tui"
install -m 755 packaging/systemstatus-update "$root/usr/bin/systemstatus-update"
sed "s|@APP@|/usr/bin/systemstatus|" systemstatus.desktop.in > "$root/usr/share/applications/systemstatus.desktop"
chmod 644 "$root/usr/share/applications/systemstatus.desktop"

install -D -m 644 systemstatus.svg "$root/usr/share/icons/hicolor/scalable/apps/systemstatus.svg"
for n in 16 24 32 48 64 128 256 512; do
  install -D -m 644 "icons/systemstatus-$n.png" "$root/usr/share/icons/hicolor/${n}x${n}/apps/systemstatus.png"
done
install -m 644 README.md "$root/usr/share/doc/systemstatus/README.md"
install -m 644 LICENSE   "$root/usr/share/doc/systemstatus/copyright"

size=$(du -sk "$root" | cut -f1)
cat > "$root/DEBIAN/control" <<CTRL
Package: systemstatus
Version: $DEBVER
Section: utils
Priority: optional
Architecture: amd64
Depends: libc6 (>= 2.35), libgcc-s1, libstdc++6, libqt6widgets6 (>= 6.4)
Recommends: pkexec
Installed-Size: $size
Maintainer: esrafilian-amir <esrafilian-amir@users.noreply.github.com>
Homepage: https://github.com/esrafilian-amir/SystemStatus
Description: Lightweight live system monitor (CPU, GPU, memory, network, disks)
 System Status shows per-thread CPU usage, temperature and frequency, NVIDIA GPU
 load, video memory and temperature, memory, network and disk activity as smooth
 live graphs, with a Turbo Boost switch.
 It is written in C++ with Qt 6 and uses very little CPU and memory.
 Also installs "systemstatus-tui", a terminal version, and "systemstatus-update",
 which installs newer releases from GitHub.
CTRL

fakeroot dpkg-deb --root-owner-group -Zxz --build "$root" "$OUT" >/dev/null
echo "Built $OUT ($(du -h "$OUT" | cut -f1))"
