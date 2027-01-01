#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
d=private/d62-work
(cd private && grep -v 'evidence/boot.jpg' d61-work/evidence/SHA256SUMS | shasum -a256 -c)
mkdir -p "$d"
cp -pR private/d61-work/{root.dmg,stage,trust.bin,kernel.macho,kernel.json} "$d/"
python3.14 - <<'PY'
import pathlib,plistlib,subprocess,re
d=pathlib.Path('private/d62-work')
job=plistlib.loads(pathlib.Path('private/d61-work/job.plist').read_bytes())
job['ProgramArguments']=['/bin/bash','--noprofile','--norc','-s']
job['StandardInPath']='/private/etc/d62-input.sh'
(d/'job.plist').write_bytes(plistlib.dumps(job))
data=pathlib.Path('hes/scripts/d62-input.sh').read_bytes()
out=subprocess.check_output(job['ProgramArguments'],input=data,env={'LC_ALL':'C'},timeout=5)
assert re.fullmatch(rb'D62 STDIN PID (\d+)\nD62 PID \1 PIPE 42 RC 0\n',out),out
print(out.decode())
PY
tmp=$(mktemp -d "$PWD/$d/mnt.XXXXXX")
hdiutil attach -nobrowse -owners off -mountpoint "$tmp" "$d/root.dmg"
trap 'hdiutil detach "$tmp"' EXIT
install -m644 "$d/job.plist" "$tmp/System/Library/LaunchDaemons/local.hes.probe.plist"
install -m444 hes/scripts/d62-input.sh "$tmp/private/etc/d62-input.sh"
hdiutil detach "$tmp"
trap - EXIT
rmdir "$tmp"
python3.14 hes/scripts/owners-d43.py "$d/root.dmg"
python3.14 hes/scripts/catalog-d62.py
