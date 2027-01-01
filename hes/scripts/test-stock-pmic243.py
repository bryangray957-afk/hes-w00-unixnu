"""Replay HES PmicDxe revision selection and initialization in synthetic memory."""
import hashlib
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn import arm64_const as arm

root = Path('private/boot-input')
image = (root/'modules/5776232e-082d-4b75-9a0e-fe1d13f7a5d9.efi').read_bytes()
assert hashlib.sha256(image).hexdigest() == 'dbdf6377a65cd1ae0313c97d6469ba48c800761d0c2a8832d51b66bcab5d35d9'
assert image in (root/'volume0.fv').read_bytes()


def replay(revision, read_error=0, failed=None):
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.mem_map(0, len(image))
    cpu.mem_write(0, image)
    cpu.mem_map(0x100000, 4096)
    cpu.reg_write(arm.UC_ARM64_REG_SP, 0x101000)
    end = 0x100000
    cpu.reg_write(arm.UC_ARM64_REG_LR, end)
    trace = []

    def service(u, pc, size, data):
        a,b,c,d = [u.reg_read(arm.UC_ARM64_REG_X0+i) for i in range(4)]
        result = 0
        if pc == 0x8ccc:
            assert (a,b,c) == (0,0x102,2)
            trace.append('revision')
            result = read_error
            if not result:
                u.mem_write(d, revision)
        elif pc == 0x77f0:
            trace.append(('delay',a))
            result = a
        elif pc != 0x1cd1c:
            assert a == 0
            if pc == 0x8c40:
                assert c == 2
                trace.append((b,bytes(u.mem_read(d,c))))
            elif pc == 0x8bb0:
                trace.append((b,c,d))
            else:
                trace.append((b,c))
            if b == failed:
                result = 4
        u.reg_write(arm.UC_ARM64_REG_X0, result)
        u.reg_write(arm.UC_ARM64_REG_PC, u.reg_read(arm.UC_ARM64_REG_LR))

    for addr in (0x8ccc,0x77f0,0x1cd1c,0x8c40,0x8bb0,0x8b10):
        cpu.hook_add(UC_HOOK_CODE, service, begin=addr, end=addr)
    cpu.emu_start(0x1e318,end,count=500)
    assert cpu.reg_read(arm.UC_ARM64_REG_PC) == end
    return trace,cpu.reg_read(arm.UC_ARM64_REG_X0)


pet = (0x1547,128,128)
init = ['revision',(0x1511,2,2),(0x1512,2,2),(0x1513,2,0),(0x1514,2),
        ('delay',90),(0x154a,bytes.fromhex('4c1d')),('delay',250),(0x1550,7),pet,('delay',150)]
alternate = ['revision',pet,('delay',150),(0x1515,2,0),(0x1546,128,0),('delay',90)]
for revision in (b'\0\0',b'\1\1',b'\0\2'):
    assert replay(revision) == (init,0)
assert replay(b'\0\1') == (alternate,0)
assert replay(b'\1\1',read_error=1) == (alternate,0)
for addr in (0x1511,0x1512,0x1513,0x1514,0x154a,0x1550,0x1547):
    assert replay(b'\1\1',failed=addr) == (init,4)
print('PmicDxe 12 simulated revision, read and write cases passed')
