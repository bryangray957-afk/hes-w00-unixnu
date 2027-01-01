#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
mkdir -p private/d22-work
work=$(mktemp -d "$PWD/private/d22-work/stage.XXXXXX")
trap 'rm -rf "$work"' EXIT
xcrun clang -target arm64-apple-macos14 -c hes/scripts/hes-pid1.S -o "$work/pid1.o"
xcrun ld -arch arm64 -static -e _start -platform_version macos 14.0 27.0 -o "$work/pid1" "$work/pid1.o"
codesign -s - -i local.hes.pid1 "$work/pid1"
codesign -v --strict "$work/pid1"
mkdir -p "$work/root"/{sbin,dev,private/var,tmp}
chmod 755 "$work/root" "$work/root"/* "$work/root/private/var"
install -m755 "$work/pid1" "$work/root/sbin/launchd"
hdiutil create -srcfolder "$work/root" -layout NONE -fs HFS+ -volname HESroot -format UDRW -size 8m "$work/root.dmg"
mv "$work/pid1" "$work/root.dmg" private/d22-work/
