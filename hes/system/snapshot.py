"""Read HES GPT and boot configuration into a new local directory only."""
import os,subprocess as sp,struct,zlib,hashlib,tempfile,json
from pathlib import Path
os.umask(0o077)
root=Path(__file__).resolve().parents[2]
old=Path.home()/'Downloads/hnubl 2/ublbackup_20261210_221538'
out=Path(tempfile.mkdtemp(prefix='android-',dir=root/'private/d105-work'))
print(out,flush=True)
def read(cmd):
 return sp.check_output(['adb','-s','AKDPBB6B17000023','exec-out',cmd],timeout=90)
def info(cmd):return read(cmd).decode().strip()
assert info('getprop ro.product.model')=='HES-W00'
def u(data,i,n=4):return int.from_bytes(data[i:i+n],'little')
def parse(h,ent):
 assert h[:8]==b'EFI PART' and 92<=u(h,12)<=4096
 t=bytearray(h[:u(h,12)]);t[16:20]=bytes(4)
 assert zlib.crc32(t)==u(h,16)
 count,size=u(h,80),u(h,84)
 assert size==128 and len(ent)>=size*count and zlib.crc32(ent[:size*count])==u(h,88)
 rows={}
 for i in range(count):
  e=ent[i*size:i*size+size]
  if e[:16]!=bytes(16):rows[i+1]=(e[56:128].decode('utf-16-le').rstrip('\0'),u(e,32,8),u(e,40,8))
 return rows
def grab(dev,lba,n):
 b=read(f'dd if=/dev/block/{dev} bs=4096 skip={lba} count={n} 2>/dev/null')
 assert len(b)==4096*n,(dev,len(b))
 return b
report={}
for dev in ['sd'+x for x in 'abcdef']:
 assert info(f'cat /sys/class/block/{dev}/queue/logical_block_size')=='4096'
 last=int(info(f'cat /sys/class/block/{dev}/size'))//8-1
 def table(lba,alt,label):
  h=grab(dev,lba,1)
  assert h[:8]==b'EFI PART' and u(h,24,8)==lba and u(h,32,8)==alt
  n=(u(h,80)*u(h,84)+4095)//4096
  assert 0<n<=64
  e=grab(dev,u(h,72,8),n)
  rows=parse(h,e)
  for name,data in [('header',h),('entries',e)]:
   (out/f'gpt_{dev}_{label}_{name}.bin').write_bytes(data)
  return rows,h,e
 rows,h,e=table(1,last,'primary')
 other,h2,e2=table(last,1,'backup')
 assert rows==other and h[40:72]==h2[40:72]  
 changes=[i for i,(a,b) in enumerate(zip(e,e2)) if a!=b]
 assert all(48<=i%128<56 for i in changes)
 if changes:print('GPT attributes',[(rows[i//128+1][0],i,e[i],e2[i]) for i in changes])
 (out/f'gpt_{dev}_mbr.bin').write_bytes(grab(dev,0,1))
 def prior(s):return (old/f'gpt_{dev}_{s}.bin').read_bytes()
 before=parse(prior('primary_header'),prior('primary_entries'))
 assert parse(prior('backup_header'),prior('backup_entries'))==before
 diff={i:[before.get(i),rows.get(i)] for i in rows.keys()|before.keys() if rows.get(i)!=before.get(i)}
 report[dev]=dict(count=len(rows),attribute_byte_offsets=changes,changed=diff,same_guid=h[56:72]==prior('primary_header')[56:72])
 print(dev,report[dev],flush=True)
(out/'comparison.json').write_text(json.dumps(report,indent=2))
for name in ['abl_a','abl_b','init_boot_a','init_boot_b','efisp','boot_a','boot_b','vendor_boot_a','vendor_boot_b','dtbo_a','dtbo_b','vbmeta_a','vbmeta_b']:
 path='/dev/block/by-name/'+name
 size=int(info('blockdev --getsize64 '+path))
 assert 0<size<=128*1024**2
 f=out/(name+'.img')
 with f.open('xb') as fd:sp.run(['adb','-s','AKDPBB6B17000023','exec-out','cat '+path],stdout=fd,check=True,timeout=100)
 assert f.stat().st_size==size and hashlib.sha256(f.read_bytes()).hexdigest()==info('sha256sum '+path).split()[0]
 print(name,'OK',flush=True)
(out/'SHA256SUMS').write_text(''.join(hashlib.sha256(f.read_bytes()).hexdigest()+'  '+f.name+'\n' for f in sorted(out.iterdir())))
