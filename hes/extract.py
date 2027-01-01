"""Offline HES-W00 device tree extraction. No USB access."""
from pathlib import Path
import hashlib
import struct
import subprocess as sp
import sys

work = Path(__file__).resolve().parent.parent / 'private'
source = Path(sys.argv[1]) if len(sys.argv)>1 else work
work.mkdir(exist_ok=True)

def check(ok, reason):
    if not ok:
        raise ValueError(reason)

def save(name, blob):
    check(blob[:4] == bytes.fromhex('d00dfeed') and
          struct.unpack_from('>I', blob, 4)[0] == len(blob), name)
    path = work/name
    path.write_bytes(blob)
    sp.run(['dtc','-qq','-I','dtb','-O','dts','-o',path.with_suffix('.dts'),path],check=True)
    return path

def prop(path, key, node='/', fmt='s'):
    return sp.check_output(['fdtget','-t',fmt,path,node,key],text=True).strip()

def read(name):
    data=(source/name).read_bytes()
    print(name,hashlib.sha256(data).hexdigest())
    return data

dt=read('dtbo_a.img')
magic,total,h,e,n,start=struct.unpack_from('>6I',dt)
check(magic==0xd7b7ab1e and 32<=h<=start and e>=32 and n==2
      and start+n*e<=total<=len(dt),'unexpected DT table')
layers={}
for i in range(n):
    size,off=struct.unpack_from('>II',dt,start+i*e)
    check(start+n*e<=off and off+size<=total,'invalid DTBO bounds')
    p=save(f'{i}.dtbo',dt[off:off+size])
    layers[prop(p,'qcom,board-id',fmt='x')]=p
first,second=layers['177d 0'],layers['1f68 0']
check(prop(first,'honor,first-dtbo-product')=='HES' and
      prop(second,'honor,second-dtbo-product')=='HES' and
      prop(second,'qcom,product_name','/fragment@0/__overlay__')=='HES-W00','wrong product')
print('HES-W00',prop(first,'model'))
if (source/'live.dtb').exists():
    live=save('running.dtb',read('live.dtb'))
    print('Running tree',prop(live,'model'),prop(live,'compatible'))
    if 'qcom,canoe' not in prop(live,'compatible').split():
        sys.exit('Unexpected platform. Verify device identity.')
    sys.exit(0)
if not (source/'vendor_boot_a.img').exists():
    print('Overlay-only validation. No live.dtb or vendor_boot_a.img available.')
    sys.exit(0)
v=read('vendor_boot_a.img')
version,page,_,_,ram=struct.unpack_from('<5I',v,8)
header,_,_,size=struct.unpack_from('<4I',v,2096)
check(v[:8]==b'VNDRBOOT' and version in (3,4) and page in (2048,4096,8192,16384)
      and 2112<=header<=page,'vendor boot header')
pos=page+((ram+page-1)//page)*page
end=pos+size
check(size and end<=len(v),'truncated DTB section')
matches=0
while pos<end:
    if v[pos]==0:
        pos+=1
        continue
    length=struct.unpack_from('>I',v,pos+4)[0]
    check(length>=40 and pos+length<=end,'bad DTB length')
    base=save(f'base-{pos:x}.dtb',v[pos:pos+length])
    out=work/f'candidate-{pos:x}.dtb'
    pos+=length
    result=sp.run(['fdtoverlay','-i',base,'-o',out,first,second],capture_output=True)
    if result.returncode:
        print(base.name,result.stderr.decode()[:200])
        continue
    save(out.name,out.read_bytes())
    print(out.name,prop(out,'model'))
    matches+=1
check(matches,'no compatible base DTB')
