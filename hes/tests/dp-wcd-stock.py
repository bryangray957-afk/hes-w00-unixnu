# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Replay the actual HES-W00 .117 WCD939x regmap calls and MG status checks."""
from pathlib import Path
from hashlib import sha256
import struct
import subprocess
import sys
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0 as X, UC_ARM64_REG_SP as SP, UC_ARM64_REG_PC as PC

root = Path(__file__).resolve().parents[2]
fw = root/'private/hes-android/stock-117/tree/vendor_boot_a/lib/modules/wcd_usbss_i2c.ko'
assert sha256(fw.read_bytes()).hexdigest() == '9a40198e2965c5a02b6b72e3fe82eef676059353b4e2b66a5415fa9bf84f1f2d'
with fw.open('rb') as f:
    module = ELFFile(f)
    symtab = module.get_section_by_name('.symtab')
    code = module.get_section_by_name('.text').data()
    calls = {r['r_offset']:symtab.get_symbol(r['r_info_sym']).name
             for r in module.get_section_by_name('.rela.text').iter_relocations()
             if r['r_info_type'] == 283}
    for name, addr in [('switch_update', 0x118c), ('standby_control_locked', 0x2160),
                       ('pd_pu_enable', 0x2240), ('display_port_switch_update', 0x2344)]:
        sym, = symtab.get_symbol_by_name('wcd_usbss_'+name)
        assert sym['st_value'] == addr
base, data, obj, bus, stack = 0x100000, 0x200000, 0x201000, 0x202000, 0x203000
m = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
m.mem_map(base, 0x4000)
m.mem_write(base, code[:0x4000])
m.mem_map(data, 0x4000)
m.mem_write(data, struct.pack('<Q', obj))
m.mem_write(obj, struct.pack('<Q', bus))
m.reg_write(SP, stack)

def run(start, stop):
    m.emu_start(base+start, base+stop, count=64)
    assert m.reg_read(PC) == base+stop, (hex(start),hex(stop),hex(m.reg_read(PC)-base))

def regs(n):
    return tuple(m.reg_read(X+i) for i in range(n))

def updates(start, *sites):
    for site in sites:
        run(start, site)
        assert calls[site] == 'regmap_update_bits_base'
        ptr, reg, mask, value, changed, async_, force = regs(7)
        assert ptr == bus and not (changed or async_ or force)
        expected.append(f'set {reg} {mask} {value&mask}')
        m.reg_write(X, 0)
        start = site+4

expected = []
for reverse in range(2):
    # .117 wcd-usb-sbu-compliance probe, followed by switch_update(1|2,1).
    m.reg_write(X+19, obj)
    updates(0x2b5c, 0x2b80, 0x2ba0)
    assert bytes(m.mem_read(obj+0x220, 1)) == b'\x01'
    m.reg_write(X+19, data)  # relocated pointer to the WCD instance
    updates(0x2254, 0x2274, 0x2298, 0x22bc, 0x22e0)
    run(0x22e4, 0x2334)
    m.mem_write(obj+0x191, b'\x01')  # codec in standby
    m.reg_write(X, 0)
    updates(0x2174, 0x21e0)
    run(0x21e4, 0x21f4)
    assert calls[0x21f4] == 'usleep_range_state' and regs(3) == (10000,10100,2)
    expected.append(f'sleep {regs(1)[0]}')
    m.reg_write(X+19, 1+reverse)
    m.reg_write(X+21, data)
    updates(0x1334, 0x1354, 0x1378)
    run(0x137c, 0x1384)
    assert regs(2) == (obj, 1+reverse)
    m.reg_write(X+20, obj)
    updates(0x2378, 0x2394, 0x23c0, 0x23e0)
    run(0x23e4, 0x23f4)
    assert calls[0x23f4] == 'regmap_read' and regs(3) == (bus,0x407,stack+4)
    for mg in range(256):
        m.mem_write(stack+4, struct.pack('<I',mg))
        m.reg_write(X, 0)
        run(0x23f8, 0x243c)  # skip printk; run the real mask and comparison
        m.emu_start(base+0x2440, base+0x23fc, count=16)
        pc = m.reg_read(PC)-base
        if pc == 0x23fc:
            assert not m.reg_read(X)
            expected.append(f'MG {reverse} {mg}')
        else:
            assert pc == 0x2474
            run(0x2478, 0x23fc)
            assert m.reg_read(X) == 0xffffffea
got = subprocess.check_output([sys.argv[1], '--stock'], text=True).splitlines()
assert expected == got, (expected, got)
print('HES .117 ARM64 WCD compliance, wake, AUX routes and all 512 MG decisions match OK')
