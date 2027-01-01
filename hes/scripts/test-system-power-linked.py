"""Exercise the final ARM64 PE hook through IODTPlatformExpert. No physical SMC."""
from pathlib import Path
import re
import struct
import subprocess
import sys
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED, UC_HOOK_MEM_WRITE
from unicorn.arm64_const import (UC_CPU_ARM64_MAX, UC_ARM64_REG_X0 as X0, UC_ARM64_REG_LR as LR,
                                 UC_ARM64_REG_SP as SP, UC_ARM64_REG_PC as PC)
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
from hes_macho_pages import page_data

if not __debug__:raise SystemExit('requires assertions')
image=Image(Path(sys.argv[1]).read_bytes())
# The release is MH_FILESET. Its top-level nlist doesn't contain the
# nested kernel's entries. Ask nm for the live, rebased symbol addresses.
nm=subprocess.check_output(['xcrun','nm','-n',sys.argv[1]],text=True)
symbols={n:int(a,16) for a,n in re.findall(r'(?m)^([0-9a-f]+) [SsTtBbDd] (\S+)$',nm)}
mask=(1<<44)-1
high=symbols['_hes_system_transition']&~mask
def sym(name):
    a=symbols[name]
    assert a&~mask==high
    return a&mask

attach=sym('_hes_psci_attach')
finish=sym('_hes_system_transition')
platform=sym('__ZN18IODTPlatformExpert11haltRestartEj')
slot=sym('_PE_halt_restart')
segment,=(s for s in image.segments if s['va']<=(slot|high)<s['va']+s['size'])
assert segment['name'] in ('__DATA','__NATIVE_DATA')
stack,stop=0x200000,0x300000
version,features,off,reset=0x84000000,0x8400000a,0x84000008,0x84000009
smc=b'\x03\x00\x00\xd4'
barrier=b'\x9f\x3f\x03\xd5'
other=0x45aa1234
# Apply the image's rebases for the hook if a linker used a GOT load
# instead of relaxing the reference to a PC-relative address.
refs=[a&mask for a,data in image.fixups().items() if data[0]==slot|high]

def run(ver,support,owner=None):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    u.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    u.mem_map(stack,0x4000)
    u.mem_map(stop,4096)
    def fault(cpu,kind,at,*args):
        page=at&~4095
        assert page>0x100000000 and at<=mask,hex(at)
        data=page_data(image,page|high)
        cpu.mem_map(page,4096)
        cpu.mem_write(page,data)
        for ptr in refs:
            if ptr&~4095==page:cpu.mem_write(ptr,struct.pack('<Q',slot))
        return True
    fault(u,None,slot)
    def current():
        return int.from_bytes(u.mem_read(slot,8),'little')
    assert current()==0
    def claim():
        u.mem_write(slot,struct.pack('<Q',other))
    if owner=='early':claim()
    calls=[]
    writes=[]
    def step(cpu,at,size,ctx):
        if bytes(cpu.mem_read(at,4))!=smc:return
        assert bytes(cpu.mem_read(at-4,4))==barrier
        fn,arg,zero2,zero3=[cpu.reg_read(X0+i) for i in range(4)]
        assert (zero2,zero3)==(0,0)
        calls.append((fn,arg))
        if fn==version:
            rc=ver
        elif fn==features:
            assert arg in (off,reset)
            rc=0 if support&(1 if arg==off else 2) else -1
            if owner=='late' and arg==reset:claim()
        else:
            assert fn in (off,reset) and arg==0
            # Even a spurious successful return must not issue a second SMC.
            rc=reply
        cpu.reg_write(X0,rc&0xffffffff)
        cpu.reg_write(PC,at+4)
    u.hook_add(UC_HOOK_MEM_UNMAPPED,fault)
    u.hook_add(UC_HOOK_CODE,step)
    u.hook_add(UC_HOOK_MEM_WRITE,lambda cpu,kind,at,size,val,ctx:writes.append(at))

    def call(address,a=0,b=0):
        calls.clear()
        writes.clear()
        u.reg_write(SP,stack+0x3ff0)
        u.reg_write(LR,stop)
        u.reg_write(X0,a)
        u.reg_write(X0+1,b)
        u.emu_start(address,stop,count=240)
        assert u.reg_read(PC)==stop,(hex(address),hex(u.reg_read(PC)))
        return u.reg_read(X0)&0xffffffff
    reply=-1
    flags=0 if owner or ver<2 else 3 if ver<0x10000 else support
    assert call(attach)==flags
    requests=[] if owner=='early' else [(version,0)]
    if ver>=0x10000 and owner!='early':requests.extend([(features,off),(features,reset)])
    assert calls==requests,calls
    installed=current()
    assert installed&mask==(other if owner else finish if flags else 0)
    if owner:return
    if flags:
        assert call(attach)==0 and not calls and current()==installed
    for reply in (-1,0):
        for kind in (*range(16),0xffffffff):
            expected=[]
            if kind in (0,3) and flags&1:expected=[(off,0)]
            if kind==1 and flags&2:expected=[(reset,0)]
            assert call(finish,kind)==0xffffffff
            assert calls==expected and not writes,(kind,flags,calls,writes)
            # The real platform spins forever for kPEHangCPU.
            if kind==2:continue
            result=call(platform,0,kind)
            assert result==(0 if kind==5 else 0xffffffff)
            assert calls==expected and not writes and current()==installed,(kind,flags,calls,writes)

for ver in (-1,1,2):run(ver,0)
for caps in range(4):run(0x10001,caps)
for owner in ('early','late'):run(0x10002,3,owner)
print('HES PSCI ARM64 probe, platform ownership, power off, restart, rejected calls and no fallback reset OK')
