#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d61-work
mkdir -p "$d"
tmp=$(mktemp -d "$PWD/$d/mnt.XXXXXX")
cp -pR private/d60-work/{root.dmg,stage,trust.bin} "$d/"
hdiutil attach -readonly -nobrowse -mountpoint "$tmp" private/d25-work/restore.img
trap 'hdiutil detach "$tmp"' EXIT
for file in bin/bash usr/lib/libncurses.5.4.dylib; do
 lipo "$tmp/$file" -thin arm64e -output "$d/stage/$file"
 chmod 755 "$d/stage/$file"
 codesign --verify --strict "$d/stage/$file"
 otool -L "$d/stage/$file"
done
hdiutil detach "$tmp"
trap - EXIT
python3.14 - <<'PY'
import plistlib, pathlib, subprocess,re
d=pathlib.Path('private/d61-work')
tc=(d/'trust.bin').read_bytes()
for name in ['bin/bash','usr/lib/libncurses.5.4.dylib']:
 info=subprocess.check_output(['codesign','-dvvv',d/'stage'/name],stderr=subprocess.STDOUT)
 h=bytes.fromhex(re.search(rb'^CDHash=(\w+)',info,re.M)[1].decode())
 assert h+bytes([2,0]) in [tc[i:i+22] for i in range(32,len(tc),22)]
job=plistlib.loads(pathlib.Path('private/d60-work/job.plist').read_bytes())
job['ProgramArguments']=['/bin/bash','--noprofile','--norc','-c',"""printf 'D61 BASH %s PID %s SUM %s\\n' "$BASH_VERSION" "$$" "$((19+23))" """]
(d/'job.plist').write_bytes(plistlib.dumps(job))
PY
hdiutil attach -nobrowse -owners off -mountpoint "$tmp" "$d/root.dmg"
trap 'hdiutil detach "$tmp"' EXIT
for file in bin/bash usr/lib/libncurses.5.4.dylib; do install -m755 "$d/stage/$file" "$tmp/$file"; done
install -m644 "$d/job.plist" "$tmp/System/Library/LaunchDaemons/local.hes.probe.plist"
hdiutil detach "$tmp"
trap - EXIT
rmdir "$tmp"
python3.14 hes/scripts/owners-d43.py "$d/root.dmg"
python3.14 hes/scripts/catalog-d61.py
