from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_PC
from pathlib import Path
import os
import hes_lzma
rev = os.environ.get('HES_REV', '88')
assert rev in ('88', '89', '90', '91', '92', '93', '94', '95', '96', '97', '98', '99', '100', '101', '102', '103', '104', '107','108','110','111','112','113','114','115','116','117','118','119','120','121','122','124','125','126','127','128','129','130','131','132','133','134','135','136','137','138','139','141','142','143','144','145','146','147','148','149','150','151','152','153','154','155','156','157','159','164','165','166','167','168','169','170','171','172','173','174','175','176','177','178','179','180','181','182','183','184','185','186','187','188','189','190','191','192','193','194','195','196','197','198','199','200','201','202','203','204','205','206','207','208','209','210','211','212','213','214','215','216','217','218','219','220','221','222','223','224','225','226','227','228','229','230','231','232','233','234','235','236','237','238','239','240','241','242','243')
image=Path(f'private/hes-d{rev}/hes-w00-d{rev}-debug-v4.img').read_bytes()[4096:]
quiet=os.getenv('HES_QUIET_BOOT')=='1'
daily=os.getenv('HES_DAILY')=='1'
menu=os.getenv('HES_BOOT_MENU')=='1'
probe=menu or os.getenv('HES_ENTRY_PROBE')=='1'
assert not menu or (quiet and daily)
assert not probe or (quiet and (menu or not daily))
gop=0xfc800000
visible=0x200000 if probe else 0x100000
def screen(n):
 result=bytearray(b'\xa5'*visible)
 for x,color in [(64,0xff00),(192,0xffffff)][:n]:
  for y in range(128,224):
   i=(y*1440+x)*4
   result[i:i+96*4]=color.to_bytes(4,'little')*96
 return result
capacity=hes_lzma.stored_bytes(daily)
reserved=hes_lzma.reserved_bytes(daily)
assert reserved>=capacity
assert len(image)==0x101000+capacity
assert int.from_bytes(image[16:24],'little')==len(image) and image[56:60]==b'ARMd'
for base in [0xc7800000,0x82800000,0xaa000000]:
 u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
 for addr,size in [(0xaa000000,0x1000000+reserved)] + ([(base,len(image))] if base!=0xaa000000 else []):
  u.mem_map(addr,size)
 if reserved>capacity:u.mem_write(0xab000000+capacity,b'\xa5'*(reserved-capacity))
 # The production quiet build never gets a display mapping.
 if not quiet or probe: u.mem_map(gop,visible)
 if probe: u.mem_write(gop,bytes(screen(0)))
 u.mem_write(base,image)
 fd=0xaa100000
 if base==0xaa000000:
  u.emu_start(base,fd,count=13)
  pc=u.reg_read(UC_ARM64_REG_PC)
  assert bytes(u.mem_read(pc,4)) in [bytes.fromhex('5f2003d5'),bytes.fromhex('ffffff17')],hex(pc)
  assert u.mem_read(fd,4096)==image[0x100000:0x101000]
  if probe: assert u.mem_read(gop,visible)==screen(0)
  print('overlap guard OK')
 else:
  pc=base
  if probe:
   # Stop on return from the first BL, before the first FD copy.
   i=next(i for i in range(64,4096,4) if int.from_bytes(image[i:i+4],'little')>>26==0b100101)
   pc=base+i+4
   u.emu_start(base,pc,count=30000)
   assert u.reg_read(UC_ARM64_REG_PC)==pc and not any(u.mem_read(fd,4096))
   assert u.mem_read(gop,visible)==screen(1)
  u.emu_start(pc,fd,timeout=10000000)
  assert u.reg_read(UC_ARM64_REG_PC)==fd
  assert u.mem_read(fd,0x300000)==image[4096:0x101000]+bytes([255])*0x200000
  assert u.mem_read(0xab000000,capacity)==image[0x101000:]
  if reserved>capacity:assert not any(u.mem_read(0xab000000+capacity,reserved-capacity))
  if probe:
   assert u.mem_read(gop,visible)==screen(2)
   print(hex(base),'entry probe: green before copy, green and white at FD, guard pixels intact')
  if not quiet: assert u.mem_read(0xfc8b4000,0x24000)==b'\x00\xff\0\0'*18432+b'\xff\xff\0\0'*18432
  print(hex(base),'FD, FAT, entry OK')
