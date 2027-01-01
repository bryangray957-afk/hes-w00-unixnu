from pathlib import Path
from struct import unpack_from
d=Path('private/d77-work')
b=(d/'root.dmg').read_bytes()
def num(a,i,n=4):return int.from_bytes(a[i:i+n],'big')
assert b[1024:1026]==b'H+'
bs=num(b,1064)
def fork(a,i):
 data=b''
 for j in range(i+16,i+80,8):
  start,count=unpack_from('>II',a,j)
  data+=b[start*bs:(start+count)*bs]
 size=num(a,i,8)
 assert len(data)>=size
 return data[:size]
c=fork(b,1024+272)
size=num(c,32,2)
leaf=num(c,24)
paths={1:''}
files={}
while leaf:
 a=c[leaf*size:(leaf+1)*size]
 for i in range(num(a,10,2)):
  k=num(a,size-2*i-2,2)
  r=k+2+num(a,k,2)
  kind=num(a,r,2)
  if kind not in (1,2):continue
  parent=num(a,k+2)
  name=a[k+8:r].decode('utf-16-be')
  ident=num(a,r+8)
  paths[ident]=(parent,name)
  if kind==2:files[ident]=a[r:r+248]
 leaf=num(a,0)
def path(i):
 if i==2:return ''
 p,n=paths[i]
 return path(p)+'/'+n
index={path(i):r for i,r in files.items()}
for p in ['/bin/sleep','/usr/lib/libutil.dylib','/sbin/mount_tmpfs','/usr/bin/script','/bin/bash','/usr/lib/libncurses.5.4.dylib','/usr/libexec/rc.temporaryDataVolume','/bin/echo','/usr/libexec/xpcproxy','/usr/lib/dyld','/sbin/launchd']:
 r=index[p]
 assert fork(r,88)==(d/('stage'+p)).read_bytes()
 print(p,oct(num(r,42,2)),'OK')
print([p for p in index if p.endswith('.plist')][:12])

import subprocess,re
p=d/'stage/usr/libexec/rc.temporaryDataVolume'
subprocess.run(['codesign','-v','--strict',p],check=True)
sig=subprocess.run(['codesign','-dv','--verbose=4',p],capture_output=True,check=True).stderr
cdhash=re.search(rb'^CDHash=(\w+)',sig,re.M)[1].decode()
assert cdhash=='20ccc65fcda2b29a638581197bf62f846540a7e9'
assert bytes.fromhex(cdhash) in (d/'trust.bin').read_bytes()
assert fork(index['/System/Library/LaunchDaemons/local.hes.probe.plist'],88)==(d/'job.plist').read_bytes()
print('D64 RAM probe signature, trust cache and job OK')

r=index['/private/etc/d77-input.sh']
assert fork(r,88)==Path('hes/scripts/d77-input.sh').read_bytes()
assert num(r,32)==0 and num(r,42,2)&0o777==0o444

assert fork(index['/private/etc/d77-worker.sh'],88)==Path('hes/scripts/d77-worker.sh').read_bytes()
assert fork(index['/System/Library/LaunchDaemons/local.hes.worker.plist'],88)==(d/'worker.plist').read_bytes()

assert fork(index['/private/etc/d77-control.sh'],88)==Path('hes/scripts/d77-control.sh').read_bytes()
assert fork(index['/System/Library/LaunchDaemons/local.hes.control.plist'],88)==(d/'control.plist').read_bytes()
