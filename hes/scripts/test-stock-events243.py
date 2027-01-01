"""Replay the HES EFI event poll through its first ACK, with synthetic RAM and MMIO."""
from pathlib import Path
import hashlib
import struct
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn import arm64_const as arm

root = Path('private/boot-input')
blob = (root/'modules/94f8a6a7-dc34-4101-88c1-99179cceae83.efi').read_bytes()
assert hashlib.sha256(blob).hexdigest() == '9cbd205a22a7f939db1c11afb5bdcab3299b03e237f95ca821d392338b3e081a'
assert blob in (root/'volume1.fv').read_bytes()

def replay(run, count, pos=0, event=1):
    u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    u.mem_map(0, (len(blob)+4095)&~4095)
    u.mem_write(0,blob)
    ctx, table, ring, base = 0x100000,0x102000,0x104000,0x200000
    u.mem_map(ctx,0x10000)
    u.mem_write(ctx+0x1f0,struct.pack('<Q',base))
    u.mem_write(ctx+0x200,struct.pack('<I4xBB6xQ',base,1,1,table))
    u.mem_write(table,struct.pack('<QQI',ring,ring+pos,4096))
    u.mem_write(ring+pos,struct.pack('<I',event))
    extended = (event & 0xf01)==0xc01
    nxt = (pos+4)%4096
    if extended:
        if nxt+8>4096:
            nxt=0
        u.mem_write(ring+nxt,b'abcdefgh')
        nxt=(nxt+8)%4096
    u.reg_write(arm.UC_ARM64_REG_X19,ctx)
    u.reg_write(arm.UC_ARM64_REG_SP,ctx+0xf000)
    x0,x1=arm.UC_ARM64_REG_X0,arm.UC_ARM64_REG_X1
    trace=[]
    def step(cpu,pc,size,data):
        if pc==0xbe64:
            off=cpu.reg_read(x0)-base
            trace.append(off)
            cpu.reg_write(x0,{0xc704:run<<31,0xc40c:count}[off])
            cpu.reg_write(arm.UC_ARM64_REG_PC,cpu.reg_read(arm.UC_ARM64_REG_LR))
        elif pc in (0xbe3c,0xa368):
            trace.append(pc)
        elif pc==0xbed8:
            assert cpu.reg_read(x0)==base+0xc40c
            assert cpu.reg_read(x1)==((count&0xffff0000)|(12 if extended else 4))
            out=cpu.reg_read(arm.UC_ARM64_REG_X19)
            assert cpu.mem_read(out,4)==struct.pack('<I',event)
            if extended:
                assert cpu.mem_read(out+8,8)==b'abcdefgh'
            trace.append(pc)
            cpu.emu_stop()
        elif pc in (0x63f4,0x4f14):
            trace.append(pc)
            cpu.emu_stop()
    u.hook_add(UC_HOOK_CODE,step)
    # Start after the connection predicates and before the run/stop test.
    u.emu_start(0x6348,0x100000,count=500)
    expected=[0xc704]
    if not run:
        expected.append(0x63f4)
    elif not (count&0xfffc):
        expected.extend([0xc40c,0x4f14])
    else:
        expected.extend([0xc40c,0xbe3c,0xa368,0xc40c,0xbed8])
    assert trace==expected,trace
    assert u.mem_read(table+8,8)==struct.pack('<Q',ring+(nxt if trace[-1]==0xbed8 else pos))

replay(0,4)
for count in (0,3,0x80000000):
    replay(1,count)
for pos in (0,4084,4088,4092):
    for high in (0,0x80000000):
        replay(1,high|16,pos,1)
        replay(1,high|16,pos,0xc01)
print('HES EFI 20 event cases passed: stopped, empty, DMB, 4/12 byte ACK and wrap')
