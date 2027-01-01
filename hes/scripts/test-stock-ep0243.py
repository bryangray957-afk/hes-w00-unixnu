"""HES-W00 UsbfnDwc3Dxe post-reset replay. Only synthetic memory, no device access."""
from pathlib import Path
import hashlib
import struct
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn import arm64_const as arm

root = Path('private/boot-input')
blob = (root/'modules/94f8a6a7-dc34-4101-88c1-99179cceae83.efi').read_bytes()
assert hashlib.sha256(blob).hexdigest() == '9cbd205a22a7f939db1c11afb5bdcab3299b03e237f95ca821d392338b3e081a'
assert blob in (root/'volume1.fv').read_bytes()

def replay(phy=0, fault='', reuse=False):
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.mem_map(0, (len(blob)+4095)&~4095)
    cpu.mem_write(0, blob)
    ctx, core, table, stack = 0x100000, 0x102000, 0x103000, 0x10f000
    base, ring = 0x200000, 0x100401000
    cpu.mem_map(ctx, 0x10000)
    cpu.mem_write(core, struct.pack('<I4xBB6xQ',base,int(fault!='capacity'),0,table))
    if reuse:
        cpu.mem_write(ctx+0x618,struct.pack('<Q',ring))
    X = arm.UC_ARM64_REG_X0
    for n,v in [(19,ctx),(20,core),(27,base)]:
        cpu.reg_write(X+n,v)
    cpu.reg_write(arm.UC_ARM64_REG_SP,stack)
    regs = {0xc200:phy}
    writes, waits, eps, alloc = [], [], [], []
    def hook(u,pc,size,data):
        if pc in (0x3f08,0x3f18,0x3f24,0x3f44,0x3f58,0x3f68,0x3f78,0x3fa4,0x3fb0,0x3fd4):
            u.emu_stop()
            return
        if pc not in (0xbe64,0xbed8,0xc140,0xc1e4,0xe81c,0xa7ec,0x8bf4,0xbf50,0x6a6c):
            return
        a,b,c,d,e,f,g,h = [u.reg_read(X+i) for i in range(8)]
        ret = 0
        if pc==0xbe64:
            assert a-base in (0xc200,0xc80c,0xc81c)
            ret = regs.get(a-base,0)
        elif pc==0xbed8:
            offset = a-base
            writes.append((offset,b))
            regs[offset] = b
        elif pc==0xc140:
            assert b==16
            u.mem_write(a,bytes(b))
        elif pc==0xc1e4:
            assert c==16
            u.mem_write(a,bytes(u.mem_read(b,c)))
        elif pc==0xe81c:
            alloc.append((a,b))
            if a==4096:
                assert b==4096
                ret = 0 if fault=='alloc' else ring
            else:
                assert (a,b)==(80,16)
                ret = 0x108000+len(alloc)*256
        elif pc==0xa7ec:
            assert (b,c,d)==(0x400,0,500000)
            waits.append(a-base)
            if fault=='wait'+str(len(waits)):
                ret = 0x80000001
            else:
                regs[a-base] &= ~b
        elif pc==0x8bf4:
            assert (a,b,d,e,f,h)==(core,0,512,0,g,80)
            eps.append(c)
            if fault=='ep'+str(c):
                ret = 0x80000001
        elif pc==0xbf50:
            assert fault=='capacity'
        elif pc==0x6a6c:
            assert regs[0xc720]==3
        u.reg_write(X,ret)
        u.reg_write(arm.UC_ARM64_REG_PC,u.reg_read(arm.UC_ARM64_REG_LR))
    cpu.hook_add(UC_HOOK_CODE,hook)
    cpu.emu_start(0x3c9c,0x3ef8,count=4000)
    stop = cpu.reg_read(arm.UC_ARM64_REG_PC)
    assert regs[0xc200]==phy
    if fault:
        assert stop==dict(capacity=0x3f24,alloc=0x3f44,wait1=0x3f18,wait2=0x3f68,
                         wait3=0x3fa4,wait4=0x3f68,wait5=0x3fa4,ep0=0x3fb0,ep1=0x3fb0)[fault]
        assert 0xc720 not in regs
        if fault in ('capacity','alloc','wait1'):
            assert 0xc408 not in regs
        return
    assert stop==0x3ef8 and eps==[0,1] and waits==[0xc80c]*3+[0xc81c]*2
    assert alloc==([] if reuse else [(4096,4096)])+[(80,16)]*2
    key=[(r,v) for r,v in writes if r in (0xc708,0xc80c,0xc81c,0xc404,0xc400,0xc408,0xc40c,0xc720)]
    assert key==[(0xc708,0x1277),(0xc80c,0x409),(0xc404,1),(0xc400,0x401000),
                 (0xc408,0x80001000),(0xc40c,0),(0xc80c,0x401),(0xc80c,0x402),
                 (0xc81c,0x401),(0xc81c,0x402),(0xc720,3)],key
    assert [v for r,v in writes if r==0xc200]==([phy&~64,phy]*5 if phy&64 else [])
    return key

if __name__=='__main__':
    for phy in (0x120,0x160):
        for reuse in (False,True):
            trace=replay(phy,reuse=reuse)
        for fault in ('capacity','alloc','wait1','wait2','wait3','wait4','wait5','ep0','ep1'):
            replay(phy,fault)
    print(' '.join(f'{r:04X}={v:08X}' for r,v in trace))
    print('Pinned Usbfn EFI: 4 normal paths and 18 simulated failure paths passed')
