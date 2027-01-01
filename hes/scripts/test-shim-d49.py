from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_PC
from pathlib import Path
image=Path('private/hes-d49/hes-w00-d49-debug-v4.img').read_bytes()[4096:]
for base in [0xc7800000,0x82800000,0xaa000000]:
 u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
 for addr,size in [(0xaa000000,0x4000000)] + ([(base,len(image))] if base!=0xaa000000 else []):
  u.mem_map(addr,size)
 u.mem_map(0xfc800000,0x100000)
 u.mem_write(base,image)
 fd=0xaa100000
 if base==0xaa000000:
  u.emu_start(base,fd,count=13)
  pc=u.reg_read(UC_ARM64_REG_PC)
  assert bytes(u.mem_read(pc,4)) in [bytes.fromhex('5f2003d5'),bytes.fromhex('ffffff17')],hex(pc)
  assert u.mem_read(fd,4096)==image[0x100000:0x101000]
  print('overlap guard OK')
 else:
  u.emu_start(base,fd,timeout=5000000)
  assert u.reg_read(UC_ARM64_REG_PC)==fd
  assert u.mem_read(fd,0x300000)==image[4096:0x101000]+bytes([255])*0x200000
  assert u.mem_read(0xab000000,0x2600000)==image[0x101000:]
  assert u.mem_read(0xfc8b4000,0x24000)==b'\x00\xff\0\0'*18432+b'\xff\xff\0\0'*18432
  print(hex(base),'FD, FAT, entry OK')
