from pathlib import Path
from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_PC
import struct,subprocess
img=Path('private/hes-d79/decoded.img')
def get(s):return subprocess.check_output(['mtype','-i',str(img),'::EFI/UniXNU/Payloads/kernel.macho'+s])
b=get('')
assert b == Path('private/d79-work/kernel.macho').read_bytes()
assert b'D49 FASTBOOT IN 10 S' in b and b'D49 FASTBOOT IN 30 S' not in b
assert b'D50 CALL' in b and b'BT %02u' in b
assert b'lockdown_mode_state_public\0' in b
assert b'D53 PROC' in b and b'D58 CD' in b and b'D58 NO ACTIVE COPY' in b
assert b'D61 FD%u' in b and b'D61 BASH PID' in b
# Optimized builds can inline all prefix comparisons. Check the linked routine instead.
import re
native=next(Path('upstream/out/hes').glob('*/*/tree/build/xnu/ios-obj/*/mach*.unstripped.noctf'))
symbols=subprocess.check_output(['nm','-n',native],text=True)
assert ' _hes_spawn_row.terminal' in symbols
entry=int(re.search(r'(?m)^([0-9a-f]+) S _hes_spawn_row$',symbols)[1],16)
segments=subprocess.check_output(['otool','-l',native],text=True)
section=re.search(r'sectname __text\s+segname __TEXT_EXEC\s+addr (0x\w+)\s+size (0x\w+)\s+offset (\d+)',segments)
base=int(section[1],16)
assert base<=entry<base+int(section[2],16)
pos=entry-base+int(section[3])
# Skip relocatable page references. Match both the comparisons and row movement.
raw=native.read_bytes()
anchor=raw[pos+128:pos+240]
assert len(anchor)==112 and b.count(anchor)==1
packed=b.index(anchor)-128
assert b[packed+320:packed+448]==raw[pos+320:pos+448]
print('D64 linked display code matches packaged kernel')
a=get('.adt')
assert b'cpu0\0' in a and b'cpu1\0' not in a and b'waiting\0' not in a
print('Single CPU ADT OK')
for name,size in [(b'chip-id',4),(b'unique-chip-id',8)]:
 field=name.ljust(32,bytes(1))
 assert a.count(field)==1,name
 offset=a.index(field)+32
 assert struct.unpack_from('<I',a,offset)[0]==size
 value=int.from_bytes(a[offset+4:offset+4+size],'little')
 assert value if size==8 else value==0x6050
field=b'kernel-ctrr-to-be-enabled'.ljust(32,bytes(1))
assert a.count(field)==1
assert struct.unpack_from('<II',a,a.index(field)+32)==(4,1)
print('ADT kernel text restriction property OK')
print('ADT chip ID and local diagnostic identity OK')
i=a.index(b'darwinboot-memory-size')
assert struct.unpack_from('<Q',a,i+36)[0]==0x100000000
for slot,color in [(1,0xff0080ff),(2,0xffff0000),(2,0xffffff00),(3,0xffff00ff),(4,0xff00ffff),(5,0xffffffff)]:
 addr=0xfc800000+2256*5760+(1320-slot*36)*4
 head=struct.pack('<4I',0xd2800010+((addr&65535)<<5),0xf2a00010+((addr>>16)<<5),0x52800011+((color&65535)<<5),0x72a00011+((color>>16)<<5))
 assert b.count(head)==1,hex(color)
 i=b.index(head)
 u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
 u.mem_map(0xf000,8192)
 u.mem_map(0xfc800000,1440*2304*4)
 u.mem_write(0x10000,b[i:i+56])
 u.emu_start(0x10000,0x10000+56,count=3000)
 assert u.reg_read(UC_ARM64_REG_PC)==0x10000+56
 assert all(u.mem_read(addr+j*5760,96)==struct.pack('<I',color)*24 for j in range(24))
 print(hex(color),'OK')
from unicorn.arm64_const import UC_ARM64_REG_X25,UC_ARM64_REG_X2
# Exercise actual map setup, including occupied L1 and full pool paths.
seq=struct.pack('<III',0xd2800011+(0x40d<<5),0xf2a00011+(0xfd40<<5),0xf2e00011+(0x60<<5))
assert b.count(seq)==1
offset=b.index(seq)-24
for used,busy in [(12,0),(15,0),(12,3)]:
 u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
 u.mem_map(0xf000,8192)
 u.mem_map(0x20000,65536)
 u.mem_write(0x10000,b[offset:offset+48])
 u.mem_write(0x20018,struct.pack('<Q',busy))
 u.reg_write(UC_ARM64_REG_X25,0x20000)
 u.reg_write(UC_ARM64_REG_X2,0x20000+4096*used)
 u.emu_start(0x10000,0x10030,count=2 if busy else (6 if used==15 else 12))
 valid=not busy and used<15
 assert (u.reg_read(UC_ARM64_REG_PC)==0x10030)==valid
 assert int.from_bytes(u.mem_read(0x20018,8),'little')==(0x2f003 if valid else busy)
 assert int.from_bytes(u.mem_read(0x2f000+490*8,8),'little')==(0x600000fd40040d if valid else 0)
print('HES framebuffer L1/L2 and collision checks OK')
