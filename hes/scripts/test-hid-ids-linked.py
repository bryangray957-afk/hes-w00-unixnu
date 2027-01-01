"""Replay the linked report encoder for every subset of the ten contact IDs."""
from pathlib import Path
import re
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_PROT_READ, UC_PROT_EXEC
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_X0,
                                UC_ARM64_REG_X1, UC_ARM64_REG_PC, UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

if not __debug__:
    raise SystemExit('requires assertions')
kernel = Path(sys.argv[1])
image = Image(kernel.read_bytes())
nm = subprocess.check_output(['xcrun', 'nm', '-n', kernel], text=True)
mask = (1 << 44) - 1
symbols = {n: int(a, 16) for a, n in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$', nm)}
pc = symbols['_hes_hid_wire_ids']
entry = symbols['__ZN14NativeHidInput9touchSendEv']
end = min(a for a in symbols.values() if a > entry)
assert sum(int.from_bytes(image.read(addr, 4), 'little') == 0x94000000 | (((pc-addr)//4) & 0x3ffffff)
           for addr in range(entry, end, 4)) == 1, 'expected one call from touchSend'
cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
start = pc & ~4095
cpu.mem_map(start & mask, 8192, UC_PROT_READ | UC_PROT_EXEC)
cpu.mem_write(start & mask, image.read(start, 8192))
base, stack, stop = 0x20000000, 0x20100000, 0x21000000
cpu.mem_map(base, 4096)
cpu.mem_map(stack, 4096)


def check(ids, count, mixed):
    guard = bytes(range(17))
    report = bytearray(62)
    report[0], report[-1] = 3, count & 255
    for i, ident in enumerate(ids):
        # Tip-up (flags zero or valid only) and down carry the same ID.
        report[1+6*i:7+6*i] = bytes([3 if not mixed or i % 2 else 2, ident,
                                      i+11, i+22, i+33, i+44])
    cpu.mem_write(base, guard + report + guard)
    if count <= 10:
        assert len(ids) == count
        for i, ident in enumerate(ids):
            report[2+6*i] = 1 + ident
    for reg, value in ((UC_ARM64_REG_X0, base + len(guard)), (UC_ARM64_REG_X1, count),
                       (UC_ARM64_REG_SP, stack+4080), (UC_ARM64_REG_LR, stop)):
        cpu.reg_write(reg, value)
    cpu.emu_start(pc & mask, stop, count=1000)
    assert cpu.reg_read(UC_ARM64_REG_PC) == stop
    assert cpu.mem_read(base, 2*len(guard)+62) == guard + report + guard, (ids, count, mixed)


for subset in range(1024):
    active = [i for i in range(10) if subset & (1 << i)]
    check(active, len(active), False)
    check(active[::-1], len(active), True)
for count in (11, 255, 0xffffffff):
    check(range(10), count, True)
print('ARM64 touchSend: 2048 subsets/orderings and 3 invalid counts, lifts, guards and padding OK')
