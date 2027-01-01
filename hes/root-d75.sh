#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d75-work
(cd private && grep -v 'evidence/boot.jpg' d61-work/evidence/SHA256SUMS | shasum -a256 -c)
mkdir -p "$d"
cp -pR private/d61-work/{root.dmg,stage,trust.bin} "$d/"
python3.14 - <<'PY'
import tempfile, pathlib,plistlib,subprocess,re
d=pathlib.Path('private/d75-work')
job=plistlib.loads(pathlib.Path('private/d61-work/job.plist').read_bytes())
job['ProgramArguments']=['/bin/bash','--noprofile','--norc','-s']
job['StandardInPath']='/private/etc/d75-input.sh'
(d/'job.plist').write_bytes(plistlib.dumps(job))
data=pathlib.Path('hes/scripts/d75-input.sh').read_bytes()
worker=dict(job, RunAtLoad=False, WatchPaths=['/private/tmp/request'], Label='local.hes.worker',StandardInPath='/private/etc/d75-worker.sh')
(d/'worker.plist').write_bytes(plistlib.dumps(worker))
control=dict(job,Label='local.hes.control',StandardInPath='/private/etc/d75-control.sh')
(d/'control.plist').write_bytes(plistlib.dumps(control))
for script in ['input','worker','control']:
    subprocess.run(['/bin/bash','-n','hes/scripts/d75-'+script+'.sh'],check=True)

PY
tmp=$(mktemp -d "$PWD/$d/mnt.XXXXXX")
mkdir -p "$d/stage/usr/bin"
hdiutil attach -readonly -nobrowse -mountpoint "$tmp" private/d25-work/restore.img
trap 'hdiutil detach "$tmp"' EXIT
lipo "$tmp/usr/bin/script" -thin arm64e -output "$d/stage/usr/bin/script"
lipo "$tmp/usr/lib/libutil.dylib" -thin arm64e -output "$d/stage/usr/lib/libutil.dylib"
codesign --verify --strict "$d/stage/usr/lib/libutil.dylib"
lipo "$tmp/bin/sleep" -thin arm64e -output "$d/stage/bin/sleep"
codesign --verify --strict "$d/stage/bin/sleep"
lipo "$tmp/sbin/mount_tmpfs" -thin arm64e -output "$d/stage/sbin/mount_tmpfs"
chmod 755 "$d/stage/usr/bin/script" "$d/stage/sbin/mount_tmpfs"
codesign --verify --strict "$d/stage/sbin/mount_tmpfs"
hdiutil detach "$tmp"
trap - EXIT
codesign --verify --strict "$d/stage/usr/bin/script"
python3.14 - <<'CHECK'
from pathlib import Path
import re,subprocess
w=Path('private/d75-work')
for binary in ['stage/bin/sleep','stage/usr/bin/script','stage/sbin/mount_tmpfs','stage/usr/lib/libutil.dylib']:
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
install -m755 "$d/stage/bin/sleep" "$tmp/bin/sleep"
install -m644 "$d/control.plist" "$tmp/System/Library/LaunchDaemons/local.hes.control.plist"
install -m444 hes/scripts/d75-control.sh "$tmp/private/etc/d75-control.sh"
install -m644 "$d/worker.plist" "$tmp/System/Library/LaunchDaemons/local.hes.worker.plist"
install -m444 hes/scripts/d75-worker.sh "$tmp/private/etc/d75-worker.sh"
install -m644 "$d/job.plist" "$tmp/System/Library/LaunchDaemons/local.hes.probe.plist"
install -m444 hes/scripts/d75-input.sh "$tmp/private/etc/d75-input.sh"
hdiutil detach "$tmp"
trap - EXIT
rmdir "$tmp"
python3.14 hes/scripts/owners-d43.py "$d/root.dmg"
python3.14 hes/scripts/catalog-d75.py
