# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Check the SOCCP wire payload against the .117 UCSI driver, including its v2 write size."""
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0 as X, UC_ARM64_REG_PC as PC

root = Path(__file__).resolve().parents[2]
tree = root / 'private/hes-android/stock-117/tree'
for partition in ('vendor_boot_a', 'vendor_dlkm'):
    fw = tree / partition / 'lib/modules/ucsi_qti_glink.ko'
    assert sha256(fw.read_bytes()).hexdigest() == 'ac9aa156e14c2924a2d0fe1b68ab8b59e639ab7849781db23c1e28b896711aae'
with fw.open('rb') as f:
    module = ELFFile(f)
    sym, = module.get_section_by_name('.symtab').get_symbol_by_name('ucsi_qti_glink_write')
    assert (sym['st_value'], sym['st_size']) == (0x106c, 580)
    code = module.get_section_by_name('.text').data()

base, obj, value = 0x100000, 0x200000, 0x201000
m = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
m.mem_map(base, 0x2000)
m.mem_write(base, code[:0x2000])
m.mem_map(obj, 0x2000)
expected = bytearray()
for version in (0x100, 0x110, 0x120, 0x200, 0x210):
    for command in (0x10012, 1, 0x80010005, 6, 0xd8050005, 0x20004, 0x10004):
        # Enter after the fixed-size memset. Stop before sending anything
        # to the PMIC. X2 is the actual length passed to pmic_glink_write.
        m.mem_write(obj, bytes(0x550) + struct.pack('<H', version))
        m.mem_write(value, struct.pack('<Q', command))
        m.reg_write(X + 19, obj)
        m.reg_write(X + 21, value)
        m.emu_start(base + 0x10e0, base + 0x1128, count=32)
        assert m.reg_read(PC) == base + 0x1128
        size = m.reg_read(X + 2)
        assert size == (64 if version <= 0x120 else 544)
        expected.extend(m.mem_read(obj + 0x330, size))
assert subprocess.check_output([sys.argv[1], '--wire']) == expected
print('HES .117 UCSI: 5 versions, 35 ARM64 control/ACK writes, 64/544-byte GLINK envelopes match')
