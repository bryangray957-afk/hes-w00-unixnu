from pathlib import Path
from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_PC
import struct,subprocess
img=Path('private/hes-d5/hes-w00-d5-debug-v4.img')
def get(s):return subprocess.check_output(['mtype','-i',str(img)+'@@3153920','::EFI/UniXNU/Payloads/kernel.macho'+s])
b=get('')
a=get('.adt')
i=a.index(b'darwinboot-memory-size')
assert struct.unpack_from('<Q',a,i+36)[0]==0x100000000
for slot,color in [(1,0xff0080ff),(2,0xffff0000),(2,0xffffff00),(3,0xffff00ff)]:
 addr=0xfc800000+2256*5760+(1320-slot*36)*4
 head=struct.pack('<4I',0xd2800010+((addr&65535)<<5),0xf2a00010+((addr>>16)<<5),0x52800011+((color&65535)<<5),0x72a00011+((color>>16)<<5))
 assert b.count(head)==1,hex(color)
 i=b.index(head)
 u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
 u.mem_map(0x10000,4096)
 u.mem_map(0xfc800000,1440*2304*4)
 u.mem_write(0x10000,b[i:i+56])
 u.emu_start(0x10000,0x10000+56,count=3000)
 assert u.reg_read(UC_ARM64_REG_PC)==0x10000+56
 assert all(u.mem_read(addr+j*5760,96)==struct.pack('<I',color)*24 for j in range(24))
 print(hex(color),'OK')
