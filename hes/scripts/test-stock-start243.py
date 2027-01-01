"""Replay UsbfnDwc3Dxe's start-transfer branch on synthetic EP0 OUT data."""
from pathlib import Path
import hashlib
import struct
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn import arm64_const as arm

root = Path('private/boot-input')
blob = (root/'modules/94f8a6a7-dc34-4101-88c1-99179cceae83.efi').read_bytes()
assert hashlib.sha256(blob).hexdigest() == '9cbd205a22a7f939db1c11afb5bdcab3299b03e237f95ca821d392338b3e081a'
assert blob in (root/'volume1.fv').read_bytes()

def replay(run, suspend, busy_reads, initially_busy=False):
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.mem_map(0,len(blob))
    cpu.mem_write(0,blob)
    core, ep, buf, stack = range(0x100000,0x104000,0x1000)
    state = core+0x18
    base, trb = 0x200000,0x300000
    cpu.mem_map(core,0x10000)
    cpu.mem_write(core,struct.pack('<I',base))
    cpu.mem_write(ep+0x14,bytes([1]))
    cpu.mem_write(core+0x20,struct.pack('<Q',buf))
    cpu.mem_write(buf+8,struct.pack('<QQI',0x100401000,trb,4096))
    cpu.mem_write(ep+0x28,struct.pack('<Q',trb+32))
    cpu.mem_write(0x16500,struct.pack('<Q',core+0x200))
    cpu.mem_write(core+0x2f8,struct.pack('<Q',0x10e000))
    X = arm.UC_ARM64_REG_X0
    cpu.reg_write(X,core)
    cpu.reg_write(X+1,ep)
    cpu.reg_write(arm.UC_ARM64_REG_LR,0x10d000)
    cpu.reg_write(arm.UC_ARM64_REG_SP,stack)
    phy = 0x1200 | (suspend<<6)
    regs = {0xc704:run<<31,0xc70c:0,0xc200:phy,0xc80c:0x406 if initially_busy else 0}
    trace,delays,checks = [],[],[]
    def step(u,pc,size,data):
        if pc==0xbe3c:
            trace.append('dmb')
        if pc==0xa7ec:
            assert [u.reg_read(X+i) for i in range(4)]==[base+0xc80c,1024,0,10000]
            trace.append('wait')
        if pc not in (0xbe64,0xbed8,0x10e000):
            return
        addr=u.reg_read(X)-base
        if pc==0x10e000:
            delays.append(u.reg_read(X))
        elif pc==0xbe64:
            if addr==0xc80c and u.reg_read(arm.UC_ARM64_REG_LR)==0x90f0:
                trace.append('pre-read')
            elif addr==0xc80c and regs[addr]:
                checks.append(1)
                if len(checks)>busy_reads:
                    regs[addr]&=~1024
            u.reg_write(X,regs[addr])
        else:
            regs[addr]=u.reg_read(X+1)&0xffffffff
            trace.append((addr,regs[addr]))
        u.reg_write(arm.UC_ARM64_REG_PC,u.reg_read(arm.UC_ARM64_REG_LR))
    cpu.hook_add(UC_HOOK_CODE,step)
    # Stop at the native busy branch, before any logging or error handling.
    if initially_busy:
        cpu.emu_start(0x9b58,0x91d0,count=50000)
        assert cpu.reg_read(arm.UC_ARM64_REG_PC)==0x91d0
        assert trace==([(0xc200,phy&~64)] if suspend else [])+['pre-read']
        return
    cpu.emu_start(0x9b58,0x10d000,count=50000)
    assert cpu.reg_read(arm.UC_ARM64_REG_PC)==0x10d000
    assert cpu.reg_read(X)==0
    expected=[(0xc200,phy&~64)] if suspend else []
    expected.extend(['pre-read',(0xc800,0),(0xc804,0x401020),(0xc808,1),'dmb',(0xc80c,0x406|(run<<8))])
    if suspend:
        expected.append((0xc200,phy))
    if not run:
        expected.append('wait')
    assert trace==expected,(trace,expected)
    assert delays==[10]*(0 if run else min(busy_reads,1001))
    assert len(checks)==(0 if run else min(busy_reads+1,1001)+1)
    assert int.from_bytes(cpu.mem_read(state,4),'little')==(4 if run else 2)

for running in (0,1):
    for suspended in (0,1):
        for busy in (0,3,1000,1005):
            replay(running,suspended,busy)
print('HES EFI 16 start-transfer cases passed: stopped 0406 / running 0506, SUSPHY, waits')

for running in (0,1):
    for suspended in (0,1):
        replay(running,suspended,0,initially_busy=True)
print('HES EFI pre-read: 4 initially busy cases branch before any EP0 parameter writes')

# Exercise the EFI MMIO helpers themselves, with an ordinary memory page in
# place of hardware. The replay above intercepts calls to those helpers.
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE
def helper_replay():
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.mem_map(0,len(blob))
    cpu.mem_write(0,blob)
    cpu.mem_map(0x200000,0x10000)
    cpu.reg_write(arm.UC_ARM64_REG_SP,0x201000)
    trace=[]
    def access(u,kind,addr,size,value,data):
        assert size==4
        trace.append(('W' if kind==UC_MEM_WRITE else 'R',addr))
    cpu.hook_add(UC_HOOK_MEM_READ|UC_HOOK_MEM_WRITE,access,begin=0x20c800,end=0x20c80f)
    def invoke(pc,addr,value):
        cpu.reg_write(arm.UC_ARM64_REG_X0,addr)
        cpu.reg_write(arm.UC_ARM64_REG_X1,value)
        cpu.reg_write(arm.UC_ARM64_REG_LR,0x202000)
        cpu.emu_start(pc,0x202000,count=64)
        assert cpu.reg_read(arm.UC_ARM64_REG_PC)==0x202000
        return cpu.reg_read(arm.UC_ARM64_REG_W0)
    for op in (0x406,0x506):
        trace.clear()
        for addr,value in [(0x20c800,0),(0x20c804,0x401020),(0x20c808,1),(0x20c80c,op)]:
            if addr==0x20c80c:
                invoke(0xbe3c,0,0)
            assert invoke(0xbed8,addr,value)==value
            assert bytes(cpu.mem_read(addr,4))==struct.pack('<I',value)
        assert invoke(0xbe64,0x20c80c,0)==op
        assert trace==[('W',0x20c800),('W',0x20c804),('W',0x20c808),('W',0x20c80c),('R',0x20c80c)]
helper_replay()
print('EFI helpers: one 32-bit access per call on synthetic memory, no implicit write readback')
