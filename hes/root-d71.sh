#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d71-work
(cd private && grep -v 'evidence/boot.jpg' d61-work/evidence/SHA256SUMS | shasum -a256 -c)
mkdir -p "$d"
cp -pR private/d61-work/{root.dmg,stage,trust.bin} "$d/"
python3.14 - <<'PY'
import tempfile, pathlib,plistlib,subprocess,re
d=pathlib.Path('private/d71-work')
job=plistlib.loads(pathlib.Path('private/d61-work/job.plist').read_bytes())
job['ProgramArguments']=['/bin/bash','--noprofile','--norc','-s']
job['StandardInPath']='/private/etc/d71-input.sh'
(d/'job.plist').write_bytes(plistlib.dumps(job))
data=pathlib.Path('hes/scripts/d71-input.sh').read_bytes()
with tempfile.TemporaryDirectory() as scratch:
    out=subprocess.check_output(job['ProgramArguments'],input=data.replace(b'/sbin/mount_tmpfs',b'/usr/bin/true').replace(b'TMPDIR=/private/tmp',b'TMPDIR='+scratch.encode()),env={'LC_ALL':'C','TMPDIR':'/dev/null'},timeout=10)
assert b'D64 CHILD APPEND SUM 42' in out and out.endswith(b'D64 D71 PTY FILE OK RC 0\n'),out
assert all(len(x)<63 for x in out.splitlines()),out
print(out.decode())
PY
tmp=$(mktemp -d "$PWD/$d/mnt.XXXXXX")
mkdir -p "$d/stage/usr/bin"
hdiutil attach -readonly -nobrowse -mountpoint "$tmp" private/d25-work/restore.img
trap 'hdiutil detach "$tmp"' EXIT
lipo "$tmp/usr/bin/script" -thin arm64e -output "$d/stage/usr/bin/script"
lipo "$tmp/usr/lib/libutil.dylib" -thin arm64e -output "$d/stage/usr/lib/libutil.dylib"
codesign --verify --strict "$d/stage/usr/lib/libutil.dylib"
lipo "$tmp/sbin/mount_tmpfs" -thin arm64e -output "$d/stage/sbin/mount_tmpfs"
chmod 755 "$d/stage/usr/bin/script" "$d/stage/sbin/mount_tmpfs"
codesign --verify --strict "$d/stage/sbin/mount_tmpfs"
hdiutil detach "$tmp"
trap - EXIT
codesign --verify --strict "$d/stage/usr/bin/script"
python3.14 - <<'CHECK'
from pathlib import Path
import re,subprocess
w=Path('private/d71-work')
for binary in ['stage/usr/bin/script','stage/sbin/mount_tmpfs','stage/usr/lib/libutil.dylib']:
    for line in subprocess.check_output(['otool','-L',w/binary],text=True).splitlines()[1:]:
        dep=line.split()[0]
        assert (w/'stage'/dep.lstrip('/')).is_file(),dep
    info=subprocess.check_output(['codesign','-dvvv',w/binary],stderr=subprocess.STDOUT)
    digest=bytes.fromhex(re.search(rb'^CDHash=(\w+)',info,re.M)[1].decode())
    tc=(w/'trust.bin').read_bytes()
    assert digest+bytes([2,0]) in [tc[i:i+22] for i in range(32,len(tc),22)]
CHECK
hdiutil attach -nobrowse -owners off -mountpoint "$tmp" "$d/root.dmg"
trap 'hdiutil detach "$tmp"' EXIT
mkdir -p "$tmp/usr/bin"
chmod 755 "$tmp/usr/bin"
install -m755 "$d/stage/usr/bin/script" "$tmp/usr/bin/script"
install -m755 "$d/stage/sbin/mount_tmpfs" "$tmp/sbin/mount_tmpfs"
mkdir -p "$tmp/private/tmp"
install -m755 "$d/stage/usr/lib/libutil.dylib" "$tmp/usr/lib/libutil.dylib"
install -m644 "$d/job.plist" "$tmp/System/Library/LaunchDaemons/local.hes.probe.plist"
install -m444 hes/scripts/d71-input.sh "$tmp/private/etc/d71-input.sh"
hdiutil detach "$tmp"
trap - EXIT
rmdir "$tmp"
python3.14 hes/scripts/owners-d43.py "$d/root.dmg"
python3.14 hes/scripts/catalog-d71.py
