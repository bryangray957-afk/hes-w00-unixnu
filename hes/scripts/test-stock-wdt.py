"""Trace stock HES watchdog routines offline. No SMC is passed to hardware."""
from pathlib import Path
import hashlib
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2, UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC
raw = Path('private/boot-input/uefi_a.img').read_bytes()
assert hashlib.sha256(raw).hexdigest() == '7c07347c01f541a24933e7f20a7de347c1cda6ca46b7db102fd608920612a5fa'
def trace(entry, enabled=0, arg=0):
    calls=[]
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.mem_map(0x2c000,0x3000)
    cpu.mem_write(0x2c000,raw[0x2c000:0x2f000])
    cpu.reg_write(UC_ARM64_REG_SP,0x2eff0)
    cpu.reg_write(UC_ARM64_REG_LR,0x2e000)
    cpu.reg_write(UC_ARM64_REG_X0,arg)
    def intercept(u,pc,size,data):
        calls.append(tuple(u.reg_read(r) for r in (UC_ARM64_REG_X0,UC_ARM64_REG_X1,UC_ARM64_REG_X2)))
        u.reg_write(UC_ARM64_REG_X0,0)
        u.reg_write(UC_ARM64_REG_X1,enabled)
        u.reg_write(UC_ARM64_REG_PC,pc+4)
    assert raw[0x2d0cc:0x2d0d0]==bytes.fromhex('030000d4')
    cpu.hook_add(UC_HOOK_CODE,intercept,begin=0x2d0cc,end=0x2d0cc)
    cpu.emu_start(entry,0x2e000,count=200)
    assert cpu.reg_read(UC_ARM64_REG_PC)==0x2e000
    print(hex(entry),enabled,[(hex(a),b,c) for a,b,c in calls])
    return calls
status=(0x86000006,0,0)
ping=(0x86000007,0,0)
assert trace(0x2d044)==[ping]
assert trace(0x2cf14)==[status,(0x86000005,3,0)]
assert trace(0x2cf14,1)==[status]
assert trace(0x2cf8c)==[(0x86000005,2,0)]
assert trace(0x2cfd4,arg=25000)==[(0x86000008,25000,25000),ping]
