#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d43-work
mkdir -p "$d"
tmp=$(mktemp -d "$PWD/$d/root.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/origin"
hdiutil attach -readonly -nobrowse -mountpoint "$tmp/origin" private/d25-work/restore.img
trap 'hdiutil detach "$tmp/origin" && rm -rf "$tmp"' EXIT
lipo "$tmp/origin/usr/bin/true" -thin arm64e -output "$tmp/true"
hdiutil detach "$tmp/origin"
trap 'rm -rf "$tmp"' EXIT
cp -pR private/d42-work/stage "$tmp/stage"
cp private/d42-work/{trust.bin,job.plist} "$d/"
# RAM-only diagnostic stand-in. No actual data volume creation.
install -m755 "$tmp/true" "$tmp/stage/usr/libexec/rc.temporaryDataVolume"
chmod 755 "$tmp/stage/bin"
mkdir -m 1777 "$tmp/stage/private/var/tmp"
chmod 1777 "$tmp/stage/private/tmp" "$tmp/stage/private/var/tmp"
cp private/d42-work/root.dmg "$tmp/root.dmg"
hdiutil attach -nobrowse -owners off -mountpoint "$tmp/origin" "$tmp/root.dmg"
trap 'hdiutil detach "$tmp/origin" && rm -rf "$tmp"' EXIT
install -m755 "$tmp/true" "$tmp/origin/usr/libexec/rc.temporaryDataVolume"
mkdir -p "$tmp/origin/private/var/tmp"
chmod 1777 "$tmp/origin/private/tmp" "$tmp/origin/private/var/tmp"
hdiutil detach "$tmp/origin"
trap 'rm -rf "$tmp"' EXIT
python3.14 hes/scripts/owners-d43.py "$tmp/root.dmg"
mv "$tmp/root.dmg" "$d/"
mkdir -p "$d/stage"
cp -pR "$tmp/stage/" "$d/stage/"
python3.14 hes/scripts/catalog-d43.py
