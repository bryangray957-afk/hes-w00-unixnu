"""Execute the three packed 26C5035r SkyLight layout entries in isolation."""
import struct
from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_PC,UC_ARM64_REG_X19,UC_ARM64_REG_W8,UC_ARM64_REG_CPACR_EL1
from hes_screen import MENU_HEIGHT
if not __debug__:raise SystemExit('assertions required')
start=0x246c614
code=bytearray()
for field in MENU_HEIGHT:
    name,offset,orig,new=field.split(',')
    assert name=='dyld_shared_cache_arm64e.01' and int(offset,16)==start+len(code)
    assert len(new)==len(orig)<=32
    code.extend(bytes.fromhex(new))
assert len(code)==36
cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
base=0x10000
cpu.mem_map(base,4096)
cpu.mem_map(start&~4095,4096)
cpu.mem_write(start,bytes(code))
cpu.reg_write(UC_ARM64_REG_CPACR_EL1,3<<20)
def run(radius,w,h):
    cpu.mem_write(base+400,struct.pack('<d',radius))
    cpu.mem_write(base+320,struct.pack('<dd',w,h))
    cpu.reg_write(UC_ARM64_REG_W8,0xabcdef)
    cpu.reg_write(UC_ARM64_REG_X19,base)
    cpu.emu_start(start,0x246c640,count=9)
    end=cpu.reg_read(UC_ARM64_REG_PC)
    assert end in (0x246c638,0x246c640) and cpu.reg_read(UC_ARM64_REG_X19)==base
    return None if end==0x246c640 else cpu.reg_read(UC_ARM64_REG_W8)
count=0
for w,h in ((640,1024),(672,1075),(720,1152),(800,1280),(960,1536),(1024,1638),(1440,2304)):
    for x,y in ((w,h),(h,w)):
        for radius in (0.0,-1.0,float('nan'),14.0,33.0,70.0,100.0):
            assert run(radius,x,y)==(w//15 if radius>0 else None)
            count+=1
assert run(70,0,2304) is None and run(70,1440,0) is None
assert run(64,1440,2304)==96 and run(32,720,1152)==48
print('HES SkyLight menu ARM64',count+2,'rounded, flat, HiDPI, rotation and fallback cases OK')
