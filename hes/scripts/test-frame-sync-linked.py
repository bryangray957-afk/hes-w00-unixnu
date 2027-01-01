"""Replay the *linked* XNU page walk and HES source sync, counting real DC operands."""
from pathlib import Path
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC,
                                UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2,
                                UC_CPU_ARM64_MAX)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image
from hes_macho_pages import page_data

if not __debug__:
    raise SystemExit('requires assertions')
kernel = Path(sys.argv[1])
image = Image(kernel.read_bytes())
nm = subprocess.check_output(['xcrun', 'nm', '-n', kernel], text=True)
symbols = {n: int(a, 16) for a, n in re.findall(r'(?m)^([0-9a-f]+) [SsTtDdBb] (\S+)$', nm)}
mask = (1 << 44) - 1
high = symbols['_flush_dcache64'] & ~mask
region = symbols['_FlushPoC_DcacheRegion']
assert image.read(region+24, 8) == bytes.fromhex('bf3f03d5207e0bd5')  # DMB SY, DC CIVAC X0
assert image.read(region+44, 4) == bytes.fromhex('9f3f03d5')  # DSB SY
source, size = 0x40000000, 1440*2304*8
thread, data, stop, stack = 0x20000000, 0x20001000, 0x20002000, 0x20010000
quad = b'MARK DPU SYNC4 ' in kernel.read_bytes()
unit = size//4 if quad else 256*1024
jobs = (size+unit-1)//unit
serial_regions = jobs if quad and '_hes_sync_serial' in symbols else 102
span_hooks = []
if quad:
    # R159 inlines its own eight-line loop. Track each actual DC source
    # register and both barriers instead of looking for calls into XNU.
    for name in ('_hes_sync_assist','_hes_sync_drain','_nm_v2_arm64_civac_span'):
        if name not in symbols:continue
        first = symbols[name]
        last = min(pc for pc in symbols.values() if pc>first)
        body = []
        for i,(word,) in enumerate(struct.iter_unpack('<I',image.read(first,last-first))):
            pc = first+i*4
            if word & ~31 == 0xd50b7e20:  # DC CIVAC, Xt
                assert (word & 31) < 29
                body.append((pc,UC_ARM64_REG_X0+(word & 31)))
            if word==0xd5033fbf:body.append((pc,'span_begin'))
            if word==0xd5033f9f:body.append((pc,'span_end'))
        if body:
            assert sum(isinstance(a,int) for _,a in body)>=8
            assert all(sum(a==k for _,a in body)==1 for k in ('span_begin','span_end'))
            span_hooks.extend(body)
    assert span_hooks


def replay(*, page=False, shift=12, callback=False, null=False, address=source, length=size,
           worker=None):
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)

    def load(cpu, access, address, size, value, unused):
        p = address & ~4095
        data = page_data(image, p | high)
        cpu.mem_map(p, 4096)
        cpu.mem_write(p, data)
        return True

    def put(address, value, length=8):
        cpu.mem_write(address, value.to_bytes(length, 'little'))

    cpu.hook_add(UC_HOOK_MEM_UNMAPPED, load)
    cpu.mem_map(thread, stack-thread)
    # Vendor-free HES XNU layout. The page walk and HES read the same slots.
    # ACT_CPUDATAP in the matching SMP/AMP assym.s.
    put(thread+(552 if '_sched_edge_dispatch' in symbols else 544), 0 if null else data)
    put(data+80, int(callback))
    page_shift = symbols['_PAGE_SHIFT_CONST'] & mask
    load(cpu, None, page_shift, 0, 0, None)
    put(page_shift, shift, 4)
    if '_hes_sync_pair' in symbols:
        # The linked addresses are in XNU's zero-filled data, which need
        # not have file-backed pages. Replay the initial serial policy.
        pages = {page_shift & ~4095}
        for key in ('___stack_chk_guard','_hes_sync_pair_sample'):
            va=symbols[key] & mask
            if va & ~4095 not in pages:
                load(cpu, None, va, 0, 0, None)
                pages.add(va & ~4095)
            put(va,0 if key=='_hes_sync_pair_sample' else 0xdead1234)
    skipped = min(size, (worker or 0)*unit)
    counts = dict(lines=0, barriers=0, pages=0, regions=0)

    def hook(cpu, pc, width, action):
        if action=='span_begin':
            assert counts['regions']==counts['barriers']
            assert counts['lines']*64==counts['regions']*unit
            counts['regions']+=1
            return
        if action=='span_end':
            assert counts['regions']==counts['barriers']+1
            assert counts['lines']*64==counts['regions']*unit
            counts['barriers']+=1
            return
        if isinstance(action,int):
            assert counts['regions']==counts['barriers']+1
            assert cpu.reg_read(action)==source+skipped+counts['lines']*64 < source+size
            counts['lines']+=1
            return
        value = cpu.reg_read(UC_ARM64_REG_X0)
        if action == 'line':
            assert value == source + skipped + counts['lines']*64 and value < source+size
            counts['lines'] += 1
        elif action == 'barrier':
            counts['barriers'] += 1
        elif action == 'region':
            chunk = 4096 if page else 256*1024
            assert value == source + skipped + counts['regions']*chunk
            assert cpu.reg_read(UC_ARM64_REG_X1) == min(chunk, source+size-value)
            counts['regions'] += 1
        else:
            if action == 'phys':
                assert value == source + counts['pages']*4096
                counts['pages'] += 1
            cpu.reg_write(UC_ARM64_REG_X0, thread if action == 'thread' else value)
            cpu.reg_write(UC_ARM64_REG_PC, cpu.reg_read(UC_ARM64_REG_LR))

    for pc, action in ((region, 'region'), (region+28, 'line'), (region+44, 'barrier'),
                       *span_hooks,
                       (symbols['_current_thread'], 'thread'), (symbols['_kvtophys'], 'phys')):
        cpu.hook_add(UC_HOOK_CODE, hook, action, begin=pc & mask, end=pc & mask)
    cpu.reg_write(UC_ARM64_REG_SP, stack)
    cpu.reg_write(UC_ARM64_REG_LR, stop)
    cpu.reg_write(UC_ARM64_REG_X0, address)
    cpu.reg_write(UC_ARM64_REG_X1, length)
    cpu.reg_write(UC_ARM64_REG_X2, 0)
    entry = '_flush_dcache64' if page else '_hes_sync_fp16'
    if worker is not None:
        job = stop + 4096
        put(job, source)
        put(job+8, worker, 4)
        cpu.reg_write(UC_ARM64_REG_X0, job)
        cpu.reg_write(UC_ARM64_REG_X1, 0)
        entry = '_hes_sync_assist'
    cpu.emu_start(symbols[entry] & mask, stop, count=3000000)
    assert cpu.reg_read(UC_ARM64_REG_PC) == stop and cpu.reg_read(UC_ARM64_REG_SP) == stack
    if worker is not None:
        n = int.from_bytes(cpu.mem_read(job+12, 4), 'little')
        if callback or null:
            assert not n and not any(counts.values()), counts
            return False
        assert counts == dict(lines=(size-skipped)//64, barriers=jobs-worker,
                              pages=0, regions=jobs-worker) and n == jobs-worker, counts
        return True
    if not page and not cpu.reg_read(UC_ARM64_REG_X0):
        assert not any(counts.values()), counts
        return False
    assert counts['lines'] == size//64 == 414720
    assert counts['barriers'] == counts['regions'] == (6480 if page else serial_regions)
    assert counts['pages'] == (6480 if page else 0)
    return True


assert replay(page=True)
assert replay()
if '_hes_sync_assist' in symbols:
    for start in (0, jobs//2, jobs-1, jobs):
        assert replay(worker=start)
    assert not replay(worker=0, null=True)
    assert not replay(worker=0, callback=True)
    print('ARM64 FP16 helper',jobs,'regions, delayed entry, final region, exhausted queue and CPU veto OK')
for options in (dict(address=0), dict(address=source+1), dict(address=(1 << 64)-4096),
                dict(length=0), dict(length=size-1), dict(length=size+4096),
                dict(shift=14), dict(callback=True), dict(null=True)):
    assert not replay(**options), options
print('ARM64 HES FP16: both paths cover 414720 DC CIVAC operands once in order, '
      f'6480 to {serial_regions} regions with DSB SY, 9 no-operation fallback cases OK')
