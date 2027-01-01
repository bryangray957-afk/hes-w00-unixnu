#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d103-work
python3.14 - <<'PY'
import tempfile, pathlib,plistlib,subprocess,re
d=pathlib.Path('private/d103-work')
job=plistlib.loads(pathlib.Path('private/d102-work/job.plist').read_bytes())
job['ProgramArguments']=['/bin/bash','--noprofile','--norc','-s']
job['StandardInPath']='/private/etc/d103-input.sh'
(d/'job.plist').write_bytes(plistlib.dumps(job))
data=pathlib.Path('hes/scripts/d103-input.sh').read_bytes()
control=dict(job,Label='local.hes.control',StandardInPath='/private/etc/d103-control.sh')
(d/'control.plist').write_bytes(plistlib.dumps(control))
for script in ['input','control']:
    subprocess.run(['/bin/bash','-n','hes/scripts/d103-'+script+'.sh'],check=True)

PY
tmp=$(mktemp -d "$PWD/$d/mnt.XXXXXX")
hdiutil attach -nobrowse -owners off -mountpoint "$tmp" "$d/root.dmg"
trap 'hdiutil detach "$tmp"' EXIT
rm "$tmp/private/etc/d102-input.sh" "$tmp/private/etc/d102-control.sh"
chmod 755 "$tmp/usr/sbin"
install -m755 "$d/stage/usr/sbin/sysctl" "$tmp/usr/sbin/sysctl"
install -m644 "$d/control.plist" "$tmp/System/Library/LaunchDaemons/local.hes.control.plist"
install -m444 hes/scripts/d103-control.sh "$tmp/private/etc/d103-control.sh"
install -m644 "$d/job.plist" "$tmp/System/Library/LaunchDaemons/local.hes.probe.plist"
install -m444 hes/scripts/d103-input.sh "$tmp/private/etc/d103-input.sh"
hdiutil detach "$tmp"
trap - EXIT
rmdir "$tmp"
python3.14 hes/scripts/owners-d43.py "$d/root.dmg"
python3.14 hes/scripts/catalog-d103.py
