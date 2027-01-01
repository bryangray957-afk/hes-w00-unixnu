"""Exercise the compiled HD224 probe with a simulated clock and display registers."""
from pathlib import Path
import os
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED, UC_HOOK_MEM_WRITE
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_X0, UC_ARM64_REG_X1,
                                UC_ARM64_REG_PC, UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
from hes_macho_pages import page_data

if not __debug__:
    raise SystemExit('requires assertions')
kernel = Path(sys.argv[1])
binary = kernel.read_bytes()
image = Image(binary)
# protectedSlot follows the format flag in Flip. The next 64-bit
# timestamp and the embedded latch both move by one aligned word.
flip_shift = 8 if b'MARK DPU ROTATE ' in binary else 0
nm = subprocess.check_output(['xcrun', 'nm', '-n', kernel], text=True)
mask = (1 << 44) - 1
symbols = {n: int(a, 16) for a, n in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$', nm)}
has_overlap = '__ZN12_GLOBAL__N_17Overlap3armEv' in symbols
if os.environ.get('HES_EDGE_PRESENT') == '1':
    assert has_overlap, 'paired-edge arm missing from candidate'
high = symbols['_hes_dpu_start'] & ~mask
pc, = [a for n, a in symbols.items() if n.startswith('__ZN6hesdpu7refresh5probeI')]
entry = symbols['_hes_dpu_start']
end = min(a for a in symbols.values() if a > entry)
mode165=b'HIGHBACK\0' in binary
if os.getenv('HES_HD224_165')=='1':assert mode165
def insn(addr):return int.from_bytes(image.read(addr,4),'little')
sites=[addr for addr in range(entry,end,4) if insn(addr)==0x94000000 | (((pc-addr)//4) & 0x3ffffff)]
assert len(sites)==(2 if mode165 else 1)
if mode165:
    # The first BL receives the measured rate. The second can only run
    # after the LP fallback returned 120 (cmp w0,#120; b.ne; mov w19,#120).
    fallback=sites[1]
    assert insn(fallback-12)==0x7101e01f and insn(fallback-8)&0xff00001f==0x54000001
    assert insn(fallback-4)==0x52800f13 and insn(sites[0]-4)==0xaa1303e0
elif any(n.startswith('__ZN6hesdpu7refresh5probeI') and n.endswith('ERT_j') for n in symbols):
    # The driver only calls probe after a measured 120 Hz selection.
    # The linked specialization still consumes w0 on the fixed profile.
    assert insn(sites[0]-4)==0x52800f00, 'missing mov w0,#120 before refresh::probe'
base, cb, stack, stop = 0x20000000, 0x20200000, 0x20300000, 0x20201000
intf = base + 0x18f000
offset = intf + 0x2b4
old, trial = 0x80000002, 0x80000001


def case(fault, result, expected, edge=None, hz=120):
    step_ticks,period=(116364,6) if hz==165 else (160000,8)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)

    def load(cpu, access, address, size, value, unused):
        p = address & ~4095
        data = page_data(image, p | high)
        cpu.mem_map(p, 4096)
        cpu.mem_write(p, data)
        return True
    cpu.hook_add(UC_HOOK_MEM_UNMAPPED, load)
    cpu.mem_map(base, stack-base)
    def field(name, size=4):
        address = symbols['__ZN12_GLOBAL__N_1'+str(len(name))+name+'E'] & mask
        # Unicorn invokes missing-page hooks for emulated instructions,
        # not for Python's mem_write. A linked object can span two pages.
        for page in range(address & ~4095, address+size, 4096):
            if not any(a <= page <= b for a, b, _ in cpu.mem_regions()):
                load(cpu, None, page, 0, 0, None)
        return address
    def put(addr, value, width=4):
        cpu.mem_write(addr, int(value).to_bytes(width, 'little'))
    def get(addr):
        return int.from_bytes(cpu.mem_read(addr, 4), 'little')

    # State immediately after the normal panel switch. This build folded
    # counter into a byte (0 or the known INTF1 frame counter).
    state = field('gDpu',129)
    put(state+8, base, 8)
    put(state+56, cb, 8)
    put(state+120, 0x20003)
    put(state+128, 1, 1)
    put(field('pipeMask'), 3)
    put(field('counter'), 1, 1)
    # The paired-edge binary folds the sole valid TE offset to a byte too.
    if has_overlap:
        put(field('te'), 1, 1)
    else:
        put(field('te'), 0x18f214)
    assert get(field('front')) == 0xfc800000
    for k, pipe in enumerate((base+0x2d000, base+0x36000)):
        cpu.mem_write(field('boot',64)+16*k, struct.pack('<4I', 0x237ff, 0x3020001, 5760, 0))
        for reg, value in ((0,0x237ff),(4,0x3020001),(0x14,0x90002d0),(0x18,k*720),
                           (0x4c,0xfc800000),(0x5c,5760)):
            put(pipe+reg, value)
    put(offset, old)
    put(intf+4, 0x800000)
    put(intf+0x284, 9)
    put(intf+0x288, 0x180080)
    put(intf+0x214, 0xffff1000)
    bad = {
        'flush': (base+0x20018, 1), 'format': (base+0x36000, 1),
        'position': (base+0x36018, 721), 'fault': (cb+0x58, 2),
        'mode': (intf+4, 0), 'sync': (intf+0x288, 0), 'te-off': (intf+0x284, 0),
        'extra': (base+0x3f014, 1), 'disabled': (offset, 2), 'single': (offset, trial),
    }
    if fault in bad:
        put(*bad[fault])
    writes = []
    def observe(cpu, access, addr, size, value, unused):
        assert size == 4 and addr == offset, (hex(addr), size)
        writes.append(value)
    cpu.hook_add(UC_HOOK_MEM_WRITE, observe, begin=base, end=cb+4095)
    ms = 0
    def step(cpu, pc, size, name):
        nonlocal ms
        arg = cpu.reg_read(UC_ARM64_REG_X0)
        if name == '_IOSleep':
            assert arg == 1
            ms += 1
            if ms % period == 0 and fault != 'no-te':
                put(intf+0x214, (get(intf+0x214)+(320000 if fault == 'gap' else step_ticks)) & 0xffffffff)
                if writes == [trial]:
                    if fault == 'lost':
                        put(base+0x3604c, 0xd0000000)
                    if fault == 'changed':
                        put(offset, 0x80000003)
                for reg in (intf+0xac, intf+0xa4):
                    fast = (get(offset) == trial or fault == 'already-fast') and fault != 'still-slow'
                    if fault == 'split' and reg == intf+0xa4:
                        fast = False
                    if fast or ms % (2*period) == 0:
                        put(reg, get(reg)+1)
        if name == '_absolutetime_to_nanoseconds':
            put(cpu.reg_read(UC_ARM64_REG_X1), arg, 8)
        cpu.reg_write(UC_ARM64_REG_X0, ms*1000000 if name == '_mach_absolute_time' else 0)
        cpu.reg_write(UC_ARM64_REG_PC, cpu.reg_read(UC_ARM64_REG_LR))
    for name in ('_IOSleep','_mach_absolute_time','_absolutetime_to_nanoseconds','_snprintf','_hes_record'):
        addr = symbols[name] & mask
        cpu.hook_add(UC_HOOK_CODE, step, name, begin=addr, end=addr)
    cpu.reg_write(UC_ARM64_REG_LR, stop)
    cpu.reg_write(UC_ARM64_REG_SP, stack)
    cpu.reg_write(UC_ARM64_REG_X0,hz)
    cpu.emu_start(pc & mask, stop, count=250000)
    assert cpu.reg_read(UC_ARM64_REG_PC) == stop and cpu.reg_read(UC_ARM64_REG_SP) == stack
    assert (cpu.reg_read(UC_ARM64_REG_X0), writes) == (result, expected), (fault, ms, writes)
    if edge is None:
        return
    # Resume just after the barrier for a flip to the second private BGRA
    # buffer. No writes to DPU registers are expected on any of these paths.
    def call(name, arg=0):
        cpu.reg_write(UC_ARM64_REG_X0, arg)
        cpu.reg_write(UC_ARM64_REG_LR, stop)
        cpu.emu_start(symbols[name] & mask, stop, count=250000)
        assert cpu.reg_read(UC_ARM64_REG_PC) == stop and cpu.reg_read(UC_ARM64_REG_SP) == stack
        return cpu.reg_read(UC_ARM64_REG_X0) & 0xffffffff

    overlap = field('overlap',44)
    if mode165:put(field('cadenceHz'),hz)
    queued = field('queued',36+flip_shift)
    # Offsets for this arm64 profile. Check the pre-existing Latch sentinel.
    assert get(queued+32+flip_shift) == 0xffffffff and get(queued) == 0
    if flip_shift:
        assert get(queued+8)==0
    front, target = 0x80000000, 0x82000000
    put(field('flips'),42)
    put(field('front'),front)
    put(queued,target)
    put(queued+24+flip_shift,ms*1000000,8)
    for pipe in (base+0x2d000,base+0x36000):
        put(pipe+0x4c,target)
    put(overlap+12, int(edge!='unverified'), 1)
    put(base+0x20018, 1 if edge=='partial' else 0x20003)
    put(intf+0x214, 0xffff0000 if edge=='wrap' else 320000)
    call('__ZN12_GLOBAL__N_17Overlap3armEv',overlap)
    assert get(overlap+24)==1 and get(overlap+28)==int(edge not in ('partial','unverified')), edge
    assert call('_hes_dpu_poll')==0 and get(field('front'))==front
    ms+=(13 if hz==165 else 17) if edge=='late' else period
    put(base+0x20018,0)
    for off in (0xac,0xa4):
        if off==0xa4 and edge=='split':
            continue
        put(intf+off,get(intf+off)+(2 if edge=='skip' else 1))
    ticks={'slow':320000,'wrong-mode':160000 if hz==165 else 116364}.get(edge,step_ticks)
    put(intf+0x214,(get(intf+0x214)+ticks) & 0xffffffff)
    if edge=='changed':
        put(offset,old)
    paired = edge in ('paired','wrap','guard')
    assert call('_hes_dpu_poll')==int(paired), edge
    assert get(overlap+16)==(front if paired else 0) and get(overlap+32)==int(paired)
    if not paired:
        assert get(field('front'))==front and get(queued)==target and get(field('flips'))==42
        put(intf+0xac,get(intf+0xac)+1)
        assert call('_hes_dpu_poll')==1
    assert get(field('front'))==target and get(queued)==0 and get(field('flips'))==43
    if edge!='guard':
        put(intf+0xac,get(intf+0xac)+1)
    before=ms
    assert call('__ZN12_GLOBAL__N_115releasePreviousEv')==1
    assert not get(overlap+16) and (ms>before)==(edge=='guard')
    assert get(overlap+36)==int(edge=='guard') and not get(overlap+40)
    assert writes==expected


for reason in ('flush','format','position','fault','mode','sync','te-off','extra','disabled',
               'no-te','gap','already-fast'):
    case(reason, 0, [])
case('single', 1, [])
case('normal', 2, [trial])
for reason in ('still-slow','split'):
    case(reason, 4, [trial, old])
for reason in ('lost','changed'):
    case(reason, 5, [trial])
print('Linked ARM64 INTF1: 18 scenarios, exact MMIO write set, both counters, no-write guards and rollback OK')
if has_overlap:
    edges=('paired','wrap','guard','partial','unverified','split','slow','changed','late','skip')
    for reason in edges:
        case('normal', 2, [trial], reason)
    print('Linked ARM64 paired edges: 10 scenarios, delayed reuse, counter mismatch, TE wrap and fallback OK')
if mode165:
    assert has_overlap
    for reason in edges+('wrong-mode',):
        case('normal',2,[trial],reason,hz=165)
    case('normal',2,[trial],'wrong-mode',hz=120)
    for reason in ('still-slow','split'):
        case(reason,4,[trial,old],hz=165)
    for reason in ('no-te','gap','already-fast','fault','flush'):
        case(reason,0,[],hz=165)
    for reason in ('lost','changed'):
        case(reason,5,[trial],hz=165)
    print('HD224 ARM64 165 Hz and 120 Hz fallback, wrong-mode rejection, paired counters and rollback OK')
