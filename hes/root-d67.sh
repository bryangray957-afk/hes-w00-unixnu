#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d67-work
(cd private && grep -v 'evidence/boot.jpg' d61-work/evidence/SHA256SUMS | shasum -a256 -c)
mkdir -p "$d"
cp -pR private/d61-work/{root.dmg,stage,trust.bin} "$d/"
python3.14 - <<'PY'
import pathlib,plistlib,subprocess,re
d=pathlib.Path('private/d67-work')
job=plistlib.loads(pathlib.Path('private/d61-work/job.plist').read_bytes())
job['ProgramArguments']=['/bin/bash','--noprofile','--norc','-s']
job['StandardInPath']='/private/etc/d67-input.sh'
(d/'job.plist').write_bytes(plistlib.dumps(job))
data=pathlib.Path('hes/scripts/d67-input.sh').read_bytes()
out=subprocess.check_output(job['ProgramArguments'],input=data.replace(b'/dev/console',b'/dev/null'),env={'LC_ALL':'C','TMPDIR':'/dev/null'},timeout=10)
assert b'D64 CONSOLE OPEN TTY NO' in out and out.endswith(b'D64 D67 PTY RX 42 RC 0\n'),out
assert all(len(x)<63 for x in out.splitlines()),out
print(out.decode())
PY
tmp=$(mktemp -d "$PWD/$d/mnt.XXXXXX")
mkdir -p "$d/stage/usr/bin"
hdiutil attach -readonly -nobrowse -mountpoint "$tmp" private/d25-work/restore.img
trap 'hdiutil detach "$tmp"' EXIT
lipo "$tmp/usr/bin/script" -thin arm64e -output "$d/stage/usr/bin/script"
chmod 755 "$d/stage/usr/bin/script"
hdiutil detach "$tmp"
trap - EXIT
codesign --verify --strict "$d/stage/usr/bin/script"
python3.14 - <<'CHECK'
from pathlib import Path
import re,subprocess
w=Path('private/d67-work')
info=subprocess.check_output(['codesign','-dvvv',w/'stage/usr/bin/script'],stderr=subprocess.STDOUT)
digest=bytes.fromhex(re.search(rb'^CDHash=(\w+)',info,re.M)[1].decode())
tc=(w/'trust.bin').read_bytes()
assert digest+bytes([2,0]) in [tc[i:i+22] for i in range(32,len(tc),22)]
CHECK
hdiutil attach -nobrowse -owners off -mountpoint "$tmp" "$d/root.dmg"
trap 'hdiutil detach "$tmp"' EXIT
mkdir -p "$tmp/usr/bin"
chmod 755 "$tmp/usr/bin"
install -m755 "$d/stage/usr/bin/script" "$tmp/usr/bin/script"
install -m644 "$d/job.plist" "$tmp/System/Library/LaunchDaemons/local.hes.probe.plist"
install -m444 hes/scripts/d67-input.sh "$tmp/private/etc/d67-input.sh"
hdiutil detach "$tmp"
trap - EXIT
rmdir "$tmp"
python3.14 hes/scripts/owners-d43.py "$d/root.dmg"
python3.14 hes/scripts/catalog-d67.py
