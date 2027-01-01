"""Replay completed reads against the packed ARM64 release path and emulated SMMU."""
from pathlib import Path
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED, UC_HOOK_MEM_WRITE
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_X0,
                                UC_ARM64_REG_PC, UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'upstream/kits/XnuPrelink'))
from kc_image import Image

if not __debug__:
    raise SystemExit('requires assertions')
kernel = Path(sys.argv[1])
native = Image(kernel.read_bytes())
nm = subprocess.check_output(['xcrun', 'nm', '-n', kernel], text=True)
mask = (1 << 44) - 1
symbols = {n: int(a, 16) for a, n in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$', nm)}
domain = symbols['__ZL12hesUfsDomain'] & mask
high = symbols['__ZL12hesUfsDomain'] & ~mask
release, = [a & mask for n, a in symbols.items() if n.startswith('__ZN12HesUfsDomain7release')]
expanded = any('HesUfsDomain7release' in n and n.endswith('E8expanded') for n in symbols)
assert expanded == (b'MARK S1BATCH n=' in kernel.read_bytes())


def exercise(reads, failure=None):
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    def load(cpu, access, address, size, value, unused):
        p = address & ~4095
        assert any(lo <= p | high < hi for lo, hi in native.mapped()), hex(p)
        cpu.mem_map(p, 4096)
        cpu.mem_write(p, native.read(p | high, 4096))
        return True
    cpu.hook_add(UC_HOOK_MEM_UNMAPPED, load)
    for p in {domain & ~4095, (domain + 5519) & ~4095, (domain + 4096) & ~4095,
              symbols['__ZL9hesGrPage'] & mask & ~4095}:
        load(cpu, None, p, 0, 0, None)
    cpu.mem_map(0x30000000, 0x20000)

    def put(a, n, size=8):
        cpu.mem_write(a, n.to_bytes(size, 'little'))
    def get(a, size=8):
        return int.from_bytes(cpu.mem_read(a, size), 'little')
    # ARM64 clang record layout for HesUfsDomain and its 64-byte ReturnSlots.
    # Check initialized fields before populating the synthetic device.
    assert get(domain+16, 4) == 0xffffffff and get(domain+496) == 28*4096
    assert all(get(domain+1336+i*64+24, 4) == 64 for i in range(64))
    gr, cb, global_gr, lock = 0x30000000, 0x30001000, 0x30002000, 0x30003000
    tables, caller, stack, stop = 0x30004000, 0x3000c000, 0x30020000, 0x30010000
    root, bus = 0x215000000, 0x110000000
    start = bus + 28*4096
    count = reads*2
    inuse = (1 << count)-1
    put(domain, gr)
    put(domain+8, cb)
    put(domain+16, 0, 4)
    put(domain+24, 3, 4)
    put(domain+52, 0x27, 4)
    put(domain+64, root)
    put(domain+72, inuse)
    put(domain+5512, lock)
    put(gr, 0x1f000, 4)
    put(gr+0x800, 1, 4)
    put(symbols['__ZL9hesGrPage'] & mask, global_gr)
    put(global_gr+0x800, 0x80000060, 4)
    put(cb, 0x27, 4)
    put(cb+0x30, 0x803518, 4)
    put(cb+0x20, root)
    if failure == 'sync':
        put(cb+0x7f4, 2, 4)
    for i in range(4):
        put(domain+88+16*i, tables+4096*i)
        put(domain+96+16*i, root+4096*i)
        if i:
            index = (bus >> (12+9*(4-i))) & 511
            put(tables+4096*(i-1)+8*index, (root+4096*i) | 3)
    put(domain+472, 4, 4)
    put(domain+476, 40, 4)
    put(domain+480, bus)
    put(domain+488, (1 << 36)-1)
    put(domain+496, 512*4096)
    put(domain+512, start)
    put(domain+520, 64, 4)
    leases = []
    for i in range(count):
        put(domain+524+4*i, 28, 4)
        put(domain+784+8*i, 1)
        generation = 2 if failure == 'stale' and i == count-1 else 1
        leases.append(struct.pack('<QQI4x', start+i*28*4096, generation, i))
    leaves = tables+3*4096
    for page in range(28, 28+28*count):
        group, bit = divmod(page, 32)
        at = domain+216+4*group
        put(at, get(at, 4) | 1 << bit, 4)
        put(domain+208, get(domain+208) | 1 << group)
        put(leaves+page*8, (0x234000000+page*4096) | (3 << 53) | 0xf47)
    cpu.mem_write(caller, b''.join(leases))
    for i in range(2, count, 2):
        slot = domain+1336+64*i
        cpu.mem_write(slot, struct.pack('<I4x', 2)+leases[i]+leases[i+1]+b'\1')

    writes, marks = [], []
    locked = False
    def observe(cpu, access, address, size, value, unused):
        assert locked
        writes.append((address-cb, size, value))
    cpu.hook_add(UC_HOOK_MEM_WRITE, observe, begin=cb, end=cb+4095)
    def stub(cpu, pc, size, name):
        nonlocal locked
        if name in ('_lck_mtx_lock', '_lck_mtx_unlock'):
            assert cpu.reg_read(UC_ARM64_REG_X0) == lock
            assert locked == (name == '_lck_mtx_unlock')
            locked = not locked
        else:
            assert not locked
            marks.append(name)
        cpu.reg_write(UC_ARM64_REG_X0, 0)
        cpu.reg_write(UC_ARM64_REG_PC, cpu.reg_read(UC_ARM64_REG_LR))
    for name in ('_lck_mtx_lock', '_lck_mtx_unlock', '_snprintf', '_hes_record'):
        pc = symbols[name] & mask
        cpu.hook_add(UC_HOOK_CODE, stub, name, begin=pc, end=pc)
    # This kernel specializes the receiver to its single static domain.
    for i, arg in enumerate((caller, 1, caller+24, 1)):
        cpu.reg_write(UC_ARM64_REG_X0+i, arg)
    cpu.reg_write(UC_ARM64_REG_SP, stack)
    cpu.reg_write(UC_ARM64_REG_LR, stop)
    cpu.emu_start(release, stop, count=300000)
    assert not locked and cpu.reg_read(UC_ARM64_REG_PC) == stop
    assert cpu.reg_read(UC_ARM64_REG_SP) == stack
    assert cpu.reg_read(UC_ARM64_REG_X0) == int(not failure)
    retired = min(count, 8 if expanded else 4)
    if failure:
        assert get(domain+24, 4) == 5 and get(domain+72) == inuse
        assert not get(domain+40, 4) and not marks
    else:
        assert get(domain+24, 4) == 3 and get(domain+72) == (inuse >> retired) << retired
        assert get(domain+40, 4) == retired and get(domain+5440, 4) == retired//2-1
        assert marks == (['_snprintf', '_hes_record'] if retired > 4 else [])
        for i in range(count*28):
            assert bool(get(leaves+(28+i)*8)) == (i >= retired*28)
    for i in range(2, count, 2):
        assert get(domain+1336+64*i, 4) == (2 if i >= retired else 4 if failure else 3)
    expected = [(0x620, 8, start//4096+j) for j in range(retired*28)]
    expected.append((0x7f0, 4, 0xffffffff))
    assert writes == ([] if failure == 'stale' else expected), (len(writes), writes[-1:])


for n in (1, 2, 3, 4, 5):
    exercise(n)
for fault in ('sync', 'stale'):
    exercise(4 if expanded else 2, fault)
print(f'ARM64 S1 release: up to {8 if expanded else 4} PRDs per sync, exact leaf writes, '
      'fifth command retained, failed sync and stale lease isolated')
