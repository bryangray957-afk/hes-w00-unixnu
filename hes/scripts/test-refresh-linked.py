"""Replay the HES refresh-attribute policy after the base IOMFB callback."""
from pathlib import Path
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
                                UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2,
                                UC_ARM64_REG_X19, UC_ARM64_REG_X21, UC_CPU_ARM64_MAX)
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

if not __debug__:
    raise SystemExit('requires assertions')
kernel = Path(sys.argv[1])
image = Image(kernel.read_bytes())
assert sys.argv[2:] in ([],['--packed'])
packed = bool(sys.argv[2:])
if packed:
    slot='opaque423_109663'
else:
    header = (kernel.parent/'display/OriginalLegacyFramebufferABI.h').read_text()
    slot, = re.findall(r'^#define getRefreshAttributes (opaque[0-9_]+)$',header,re.M)
nm = subprocess.check_output(['xcrun','nm','-n',kernel],text=True)
syms = {k:int(a,16) for a,k in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$',nm)}
paced = '_hes_desktop_rate' in syms
mask = (1<<44)-1
method = syms[f'__ZN19NativeLegacyDisplay{len(slot)}{slot}EPyb']
def verify_slot(index,expected):
    address=syms['__ZTV19NativeLegacyDisplay']+(index+2)*8
    entry=int.from_bytes(image.read(address,8),'little')
    assert entry>>63 and (entry>>48)&7==1 and image.base+(entry&0xffffffff)==expected
verify_slot(423,method)
high = method & ~mask
# The base method sets the original intervals. Start with its return value,
# and verify register assignments and the branch boundaries on this build.
def inst(offset):
    return int.from_bytes(image.read(method+offset,4),'little')

assert inst(0x1c)==0xaa0203f5 and inst(0x20)==0xaa0103f3
assert inst(0x40)==0xf100027f and inst(0xcc)==0xaa1403e0
entry, stop = (method+0x40)&mask, (method+0xd0)&mask
data,stack = 0x20000000,0x20001000


def replay(physical, locked, fixed=False, base=True, null=False):
    rate=60 if paced and physical==120 else physical
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    def page(cpu,access,address,size,value,unused):
        p=address&~4095
        assert any(lo <= p|high < hi for lo,hi in image.mapped()),hex(p)
        cpu.mem_map(p,4096)
        cpu.mem_write(p,image.read(p|high,4096))
        return True
    cpu.hook_add(UC_HOOK_MEM_UNMAPPED,page)
    cpu.mem_map(data,8192)
    panel=syms['__ZN12_GLOBAL__N_17panelHzE']&mask
    page(cpu,None,panel,0,0,None)
    cpu.mem_write(panel,struct.pack('<I',physical))
    original=((1<<32)//60,400000,(1<<32)//24,1000000,0xaaaa,0xbbbb)
    cpu.mem_write(data,struct.pack('<6Q',*original))
    calls=[]
    def callback(cpu,pc,size,kind):
        x,y,z = (cpu.reg_read(k) for k in (UC_ARM64_REG_X0,UC_ARM64_REG_X1,UC_ARM64_REG_X2))
        calls.append(kind)
        if kind=='arg':
            assert image.read(x|high,12)==b'vsync-fixed\0' and z==4
            if locked is not None:
                cpu.mem_write(y,struct.pack('<I',locked))
            cpu.reg_write(UC_ARM64_REG_X0,int(locked is not None))
        elif kind=='time':
            assert x==(((1<<32)//rate)*1000000000>>32)
            cpu.mem_write(y,struct.pack('<Q',x*24//1000))
        else:
            assert (x,y)==(5,rate)
        cpu.reg_write(UC_ARM64_REG_PC,cpu.reg_read(UC_ARM64_REG_LR))
    for name,kind in (('_PE_parse_boot_argn','arg'),('_nanoseconds_to_absolutetime','time'),
                      ('_native_legacy_vsync_observed','notify')):
        pc=syms[name]&mask
        cpu.hook_add(UC_HOOK_CODE,callback,kind,begin=pc,end=pc)
    for reg,value in ((UC_ARM64_REG_SP,stack),(UC_ARM64_REG_X19,0 if null else data),
                      (UC_ARM64_REG_X21,int(fixed)),(UC_ARM64_REG_X0,int(base))):
        cpu.reg_write(reg,value)
    cpu.emu_start(entry,stop,count=120)
    assert cpu.reg_read(UC_ARM64_REG_PC)==stop
    assert cpu.reg_read(UC_ARM64_REG_X0)==int(base and not null)
    expected=list(original)
    if base and not null and (60 if paced else 61)<=rate<=240:
        interval=(1<<32)//rate
        expected[:2]=[interval,(interval*1000000000>>32)*24//1000]
        if fixed or locked==1:
            expected[2:4]=expected[:2]
        assert calls==['arg','time','notify']
    else:
        assert not calls
    assert struct.unpack('<6Q',cpu.mem_read(data,48))==tuple(expected)


rates=(0,59,60,61,119,120,165,240,241)
for hz in rates:
    for arg in (None,0,1,2):
        for request_fixed in (False,True):
            replay(hz,arg,request_fixed)
replay(120,1,null=True)
replay(120,1,base=False)
print(f'HES ARM64 {slot} 120 Hz panel to {60 if paced else 120} Hz desktop, fixed/variable, fallback and invalid attributes, {8*len(rates)+2} cases OK')


def replay_mode():
    # 26C5035r IOMobileFramebuffer::get_block is const, slot 333. Check
    # every word and both guards. No caller memory for mode parameters.
    name='__ZNK19NativeLegacyDisplay9get_blockEP4taskjjPKyjPhm'
    start=syms[name]&mask
    verify_slot(333,syms[name])
    compressed=('IOMFBMaxCompressedSizeInBytes','IOMFBCompressionSupport','IOMFBAsyncRGBCompressionSupport')
    if packed:
        assert all(prop.encode()+b'\0' in image.data for prop in
                   ('PreferredTimingElements','DPTimingModeId',*compressed))
    else:
        assert 'class IOMobileFramebufferLegacy : public IOMobileFramebuffer {' in header
        generated=(kernel.parent/'display/NativeLegacyDisplay.cpp').read_text()
        assert 'setProperty("PreferredTimingElements",timings)' in generated
        assert 'set_digital_out_mode(kDisplayColorID,kDisplayTimingID)' in generated
        assert 'kDisplayColorID=100,kDisplayTimingID=1000' in generated
        assert 'setProperty("DPTimingModeId",timingID,32)' in generated
        assert all(f'putNumber(source,"{prop}",0)' in generated for prop in compressed)
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    cpu.mem_map(data,0x6000)
    output,stop=data+0x3801,data+0x4800
    def page(cpu,access,address,size,value,unused):
        p=address&~4095
        assert address>0x100000000
        cpu.mem_map(p,4096)
        cpu.mem_write(p,image.read(p|high,4096))
        return True
    cpu.hook_add(UC_HOOK_MEM_UNMAPPED,page)
    mode=struct.pack('<11I',0,100,1000,*([0]*8))
    cases=0
    def check(block=65,offset=0,count=0,length=44,pointer=output,primary=1,mapping=1):
        nonlocal cases
        cpu.mem_write(data+0x23a0,struct.pack('<Q',mapping))
        cpu.mem_write(data+0x23e1,bytes([primary]))
        cpu.mem_write(output-8,b'\xa5'*60)
        for i,v in enumerate((data,0,block,offset,0,count,pointer,length)):
            cpu.reg_write(UC_ARM64_REG_X0+i,v)
        cpu.reg_write(UC_ARM64_REG_SP,data+0x6000)
        cpu.reg_write(UC_ARM64_REG_LR,stop)
        cpu.emu_start(start,stop,count=100)
        expect=(0xe00002c7 if block!=65 else
                0xe00002c2 if offset or count or length!=44 or not pointer else
                0xe00002d8 if not primary or not mapping else 0)
        assert cpu.reg_read(UC_ARM64_REG_PC)==stop and cpu.reg_read(UC_ARM64_REG_X0)==expect
        payload=mode if not expect else b'\xa5'*44
        assert cpu.mem_read(output-8,60)==b'\xa5'*8+payload+b'\xa5'*8
        cases+=1
    for i in range(256):check(block=i)
    for i in (*range(67),1<<32|44,2**64-1):check(length=i)
    for i in (1,4,44,0xffffffff):
        check(offset=i)
        check(count=i)
    check(pointer=0)
    check(primary=0)
    check(mapping=0)
    print(f'HES ARM64 mode block 65, 44 bytes, timing 1000, color 100, {cases} cases OK')


replay_mode()
