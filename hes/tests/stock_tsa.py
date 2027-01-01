"""Offline THESCI1500 project check. No USB, target writes or host dlopen."""
from pathlib import Path
import hashlib, struct, subprocess
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import UC_ARM64_REG_X0 as X, UC_ARM64_REG_LR as LR, UC_ARM64_REG_SP as SP, UC_ARM64_REG_PC as PC

import argparse
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--vendor',action='store_true',help='test the vendor copy instead of the panel ODM copy')
parser.add_argument('--drag',action='store_true',help='replay brief signals followed by a moving contact')
parser.add_argument('--self-cap',action='store_true',help='compare missing, flat and changing self channels')
args=parser.parse_args()
vendor=args.vendor
folder="vendor/lib64" if vendor else "odm/etc/firmware/ts"
ts=Path(__file__).resolve().parents[2]/'private/hes-android/stock-117/tree'/folder
u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
api={}
imports={}
stub=0x5000000
stop=stub+0xf000
name=stub+0x10000
u.mem_map(stub,0x200000)
u.mem_write(name,b'THESCI1500\0')
u.mem_write(name+256,('/'+folder).encode()+b'/libtsa_v1.so\0')
def put(addr,value):
    u.mem_write(addr,struct.pack('<Q',value))
def string(addr):
    return bytes(u.mem_read(addr,128)).split(b'\0')[0]
def load(lib,base,digest):
    path=ts/lib
    data=path.read_bytes()
    assert hashlib.sha256(data).hexdigest()==digest
    def lines(tool,*args):
        return subprocess.check_output(['/opt/homebrew/opt/llvm/bin/llvm-'+tool,*args,path],text=True).splitlines()
    for line in lines('readelf','-l'):
        v=line.split()
        if v and v[0]=='LOAD':
            offset,addr,_,size,total=map(lambda s:int(s,16),v[1:6])
            start=addr&~4095
            u.mem_map(base+start,((addr+total+4095)&~4095)-start)
            u.mem_write(base+addr,data[offset:offset+size])
    for line in lines('nm','-D','--defined-only'):
        addr,kind,symbol=line.split()[:3]
        if kind=='T':api[symbol.split('@')[0]]=base+int(addr,16)
    for line in lines('readelf','-r'):
        v=line.split()
        if len(v)<4 or not v[2].startswith('R_AARCH64_'):continue
        if v[2]=='R_AARCH64_RELATIVE':
            target=base+int(v[3],16)
        else:
            symbol=v[4].split('@')[0]
            target=stub+len(imports)*4
            imports[target]=symbol
            if symbol=='__stack_chk_guard':target=name+512
        put(base+int(v[0],16),target)
load('libtsa_v1.so',0x1000000,'8c22ab73340e8573e3ea75770200bfaddb8f3fea9f79a96e90f65de4b85d2d49' if vendor else 'be77fd9ea1c2ec5b95196f2dec88fa87b39d5916d54dbbc9b58ce8a72c1752be')
load('libtsaprmt_v1.so',0x2000000,'fc8eed036ec4bdda16a02b2bd48c5836f6441984fdda183197f319743d823a0f' if vendor else 'd0487aae37d7a375cc93ee78c2fa32537bbe3772fe838d79c03f3ac6aa933d6c')
def libc(u,addr,size,user):
    fn=imports[addr]
    a,b,c,d=[u.reg_read(X+i) for i in range(4)]
    r=a
    if fn=='dladdr':put(b,name+256);r=1
    elif fn=='dlopen':
        assert string(a).endswith(b'libtsaprmt_v1.so'),string(a)
        r=0x2000000
    elif fn=='dlsym':r=api[string(b).decode()]
    elif fn=='dlclose':r=0
    elif fn in ('memmove','memcpy','memset'):
        assert c<=0x200000
        if c:u.mem_write(a,bytes([b&255])*c if fn=='memset' else bytes(u.mem_read(b,c)))
    elif fn in ('strcmp','strncmp'):
        left,right=string(a),string(b)
        if fn=='strncmp':left,right=left[:c],right[:c]
        r=int(left>right)-int(left<right)
    elif fn in ('strlen','__strlen_chk'):r=len(string(a))
    elif fn=='__strncat_chk':
        merged=string(a)+string(b)[:c]
        assert len(merged)<d
        u.mem_write(a,merged+b'\0')
    elif fn in ("sqrtf","sqrt","atan2","sin","cos","pow","exp","asin"):
        from unicorn.arm64_const import UC_ARM64_REG_Q0 as Q
        import math
        fmt="<f" if fn=="sqrtf" else "<d"
        value=struct.unpack_from(fmt,u.reg_read(Q).to_bytes(16,"little"))[0]
        other=struct.unpack_from(fmt,u.reg_read(Q+1).to_bytes(16,"little"))[0]
        # Bionic sqrt returns a quiet NaN for negative input.
        out=math.nan if fn in ("sqrt","sqrtf") and value<0 else getattr(math,fn.rstrip("f"))(value,*([other] if fn in ("atan2","pow") else []))
        u.reg_write(Q,int.from_bytes(struct.pack(fmt,out),"little"))
    else:raise ValueError(fn,hex(u.reg_read(LR)))
    u.reg_write(X,r)
    u.reg_write(PC,u.reg_read(LR))
u.hook_add(UC_HOOK_CODE,libc,begin=stub,end=stub+4095)
def call(symbol,*args):
    u.reg_write(SP,stub+0x1ff000)
    u.reg_write(LR,stop)
    for i in range(8):u.reg_write(X+i,args[i] if i<len(args) else 0)
    try:u.emu_start(api[symbol],stop,count=5000000)
    except Exception:
        print(symbol,hex(u.reg_read(PC)),hex(u.reg_read(LR)))
        raise
    assert u.reg_read(PC)==stop
    return u.reg_read(X)
assert call('TSA_GetVersion')==call('TSAFlashPrmt_GetVersion')
total=call('TSAFlashPrmt_GetTotalNum')
matches=[i for i in range(total) if string(call('TSAFlashPrmt_GetIndexedProjectName',i))==string(name)]

assert total==766 and matches==[765]
assert call('TSA_InitProject_UI',name)==1
expected=dict(MSRawTypeSize=2,MSRawTypeSign=0,MSDiffTypeSize=2,MSDiffTypeSign=1,
              Dim1Length=28,Dim2Length=44,Dim1Res=1440,Dim2Res=2304,
              FingerSupported=20,IDLETouchThold=100,MutualTouchTholdInIDLEMode=100,TouchThold=600)
for field,value in expected.items():
    assert call('TSA_Get'+field)==value,field
print(folder,"THESCI1500 TSA project",matches[0],expected)
# The AFE result format is independently checked against the vendor parser
# by goodix_stock.py. Synthetic inputs only. Neither Android runtime mode
# changes nor real electrode signals are available in this test.
raw=name+4096
afe=raw+0x10000
put(afe+24,raw)
put(afe+32,raw+4096)
u.mem_write(raw+4096,struct.pack("<72H",*([3000]*72)))
t=0
def scan(centres):
    global t
    frame=[3000]*1232
    for cx,cy in centres:
        for x in range(cx-1,cx+2):
            for y in range(cy-1,cy+2):frame[y*28+x]-=1500
    u.mem_write(raw,struct.pack('<1232H',*frame))
    result=call('TSA_ProcessingAFEFrame',afe,0,1000000+t*7000)
    t+=1
    assert result==0
    return call('TSA_RptTouchNum')
assert not any(scan([]) for _ in range(40))
if args.self_cap:
    for present,level,contact in ((False,0,True),(True,0,True),(True,1000,False),
                                  (True,1000,True),(True,-1000,True)):
        put(afe+32,raw+4096 if present else 0)
        line=[3000]*72
        for k in (12,13,14,48,49,50):line[k]+=level
        u.mem_write(raw+4096,struct.pack('<72H',*line))
        counts=[scan([(13,21)] if contact else []) for _ in range(9)]
        put(afe+32,raw+4096)
        u.mem_write(raw+4096,struct.pack('<72H',*([3000]*72)))
        lifts=[scan([]) for _ in range(8)]
        assert counts==([0,0]+[1]*7 if present and contact else [0]*9) and not any(lifts)
    print("TSA self channels: missing, flat, self only and both signs with mutual input OK")
    raise SystemExit(0)
if args.drag:
    # Keep the scenario order fixed. Firmware state persists across frames.
    for length in (1,2,3):
        for repeat in range(3):
            hits=[scan([(13,21)]) for _ in range(length)]
            lifts=[scan([]) for _ in range(9)]
            assert sum(hits)==int(length==3) and not any(lifts)
    drag=[scan([(7+min(i,43-i)//2,20)]) for i in range(44)]
    lifts=[scan([]) for _ in range(3)]
    assert drag==[1]*44 and lifts==[int(vendor),0,0]
    print('Synthetic 1/2 frame bursts suppressed, 3 frame bursts admitted, 44 moving frames, release',lifts)
    raise SystemExit(0)
for n in (1,2,3,6,7,10):
    centres=[(5+8*(i%3),6+9*(i//3)) for i in range(n)]
    counts=[scan(centres) for _ in range(10)]
    lifts=[scan([]) for _ in range(8)]
    assert counts[-5:]==[n]*5 and not any(lifts[1:] if vendor else lifts),(n,counts,lifts)
    print("Synthetic contacts",n,"onset",counts[:3],"release",lifts[:2])
