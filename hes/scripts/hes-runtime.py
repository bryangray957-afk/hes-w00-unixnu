"""Stage the original ARM64e launchd dependency closure from a mounted restore disk."""
import re
import shutil
import subprocess
from pathlib import Path

base = Path('private/d25-work')
source = (base / 'mnt').resolve()
stage = base / 'stage'
cache = (base / 'restore.tc').read_bytes()
pending = ['/sbin/launchd', '/usr/lib/dyld']
seen = set()
def output(*args):
    return subprocess.check_output(args, text=True, stderr=subprocess.STDOUT)
while pending:
    name = pending.pop()
    if name in seen:
        continue
    seen.add(name)
    path = (source / name.lstrip('/')).resolve()
    assert path.is_relative_to(source) and name.startswith(('/usr/lib/', '/sbin/')) and '..' not in name
    target = stage / name[1:]
    target.parent.mkdir(parents=True, exist_ok=True)
    archs = output('lipo', '-archs', path).strip().split()
    if len(archs) > 1:
        subprocess.run(['lipo',path,'-thin','arm64e','-output',target],check=True)
    else:
        shutil.copyfile(path,target)
    target.chmod(0o755)
    subprocess.run(['codesign','--verify','--strict',target],check=True)
    digest = re.search(r'^CDHash=(\w+)',output('codesign','-dvvv',target),re.M)[1]
    assert bytes.fromhex(digest) in cache,name
    for line in output('otool','-L',target).splitlines()[1:]:
        if line.startswith('\t') and 'weak)' not in line:
            pending.append(line.split(' (')[0].strip())
for directory in ('dev','private/var','private/tmp','System/Library/LaunchDaemons','Library/LaunchDaemons','private/etc'):
    (stage/directory).mkdir(parents=True,exist_ok=True)
for link in ('var','etc','tmp'):
    dest = stage/link
    if not dest.is_symlink():
        dest.symlink_to('private/'+link)
for path in [stage,*stage.rglob('*')]:
    if not path.is_symlink() and path.is_dir():
        path.chmod(0o755)
print(len(seen),'files validated',sum((stage/n[1:]).stat().st_size for n in seen))
