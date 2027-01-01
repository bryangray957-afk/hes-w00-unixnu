"""Read only named block sizes from the known HES KBL ADB transport."""
from pathlib import Path
import subprocess,re,json,os
os.umask(0o077)
d=Path(__file__).resolve().parents[2]/'private/d105-work'
serial=os.environ['ANDROID_SERIAL']
adb=['adb','-s',serial]
def shell(cmd):
    return subprocess.check_output(adb+['shell','-T',cmd],timeout=8,text=True).strip()
if not any(l.startswith(serial+'\t') or l.startswith(serial+' ') for l in subprocess.check_output(['adb','devices'],text=True).splitlines()):raise SystemExit('HES not connected')
if 'KBL native VFS' not in shell('help'):raise SystemExit('Not KBL')
names=shell('ls /dev/block/by-name').splitlines()
sizes={}
for n in names:
    if not re.fullmatch('[A-Za-z0-9_.-]+',n):raise ValueError(n)
    raw=shell('stat /dev/block/by-name/'+n)
    m=re.fullmatch(r'type=block size=(\d+)',raw)
    if not m:raise ValueError((n,raw))
    sizes[n]=int(m[1])
size=json.loads((d/'layout.json').read_text())['bytes']
out=dict(image_bytes=size,large_enough=[k for k,v in sizes.items() if v>=size],partitions=sizes)
(d/'kbl-storage.json').write_text(json.dumps(out,indent=2))
print(len(sizes),out['large_enough'],sorted(sizes.items(),key=lambda x:-x[1])[:12])
