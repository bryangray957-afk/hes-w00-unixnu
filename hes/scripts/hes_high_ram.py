"""Verify the 16 GiB HES-W00 high bank against this unit's captured DRAM maps."""
from pathlib import Path
import os
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
PLATFORM = ROOT/'private/silicium/Platforms/Honor/hesPkg'
FLOOR, LIMIT = 0x8c0000000, 0xbe5800000
BLOCK, STEP = 32 << 20, 2 << 20
OFFSET = 0x1004000
WINDOW = ((LIMIT - FLOOR - OFFSET) // STEP) * STEP
# The small ARM64 address layout also has to map the physical aperture.
# The compressor claims its pool plus a freezer reserve,
# including in mode 2 (in-memory compression, swap off). Bound both before
# KMEM startup, leaving room for the three dynamic kernel ranges.
# XNU takes a count of logical VM pages, not hardware translation units.
VM_PAGE_BYTES = 16384 if os.getenv('HES_VM16K')=='1' else 4096
KMEM_ARGS = (f'vm_compression_limit={(4 << 30) // VM_PAGE_BYTES}', 'vm_max_num_swap_files=1')


def check_budget_args(args):
    controlled = {arg.partition('=')[0] for arg in KMEM_ARGS}
    controlled.update(('vm_compressor_segment_buffer_size', 'kern.compressor_pool_multiplier',
                       '-disable_freezer_cseg_acct', 'vm_compressor', 'maxmem'))
    assert [a for a in args if a.partition('=')[0] in controlled] == list(KMEM_ARGS)
    assert [a for a in args if a.partition('=')[0] == 'window-auto'] == ['window-auto=0']


def dt(*args):
    return subprocess.check_output(['fdtget', *args[:1], str(ROOT/'private/live.dtb'), *args[1:]],
                                   text=True).strip()


def regions(node):
    cells = [int(x, 16) for x in dt('-tx', node, 'reg').split()]
    assert len(cells) % 4 == 0
    for a, b, c, d in zip(*[iter(cells)]*4):
        start, size = (a << 32) + b, (c << 32) + d
        if size:
            yield start, start + size


def check_geometry(kernel=None):
    if not __debug__:
        raise RuntimeError('assertions required')
    assert dt('-ts','/rootparam','qcom,product_name') == 'HES-W00'
    for node in ('/', '/reserved-memory'):
        for prop in ('#address-cells','#size-cells'):
            assert dt('-tu', node, prop) == '2'
    end = FLOOR
    for lo, hi in sorted(regions('/memory')):
        if lo <= end < hi:
            end = hi
    assert end >= LIMIT
    for name in dt('-l', '/reserved-memory').splitlines():
        node = '/reserved-memory/' + name
        if 'reg' in dt('-p', node).splitlines():
            for lo, hi in regions(node):
                assert hi <= FLOOR or lo >= LIMIT, (name, hex(lo), hex(hi))
    ram = []
    for line in (ROOT/'private/iomem.txt').read_text().splitlines():
        if m := re.fullmatch(r'(\s*)([0-9a-f]+)-([0-9a-f]+) : (.+)', line):
            lo, hi = int(m[2], 16), int(m[3], 16)+1
            if not m[1] and m[4] == 'System RAM':
                ram.append((lo,hi))
            else:
                assert hi <= FLOOR or lo >= LIMIT, line
    assert any(a <= FLOOR and LIMIT <= b for a,b in ram)
    assert FLOOR % BLOCK == 0 and WINDOW == 12870 << 20
    assert FLOOR + OFFSET + WINDOW <= LIMIT < FLOOR + OFFSET + WINDOW + STEP
    for file in (ROOT/'hes/scripts/prepare-uefi.py', PLATFORM/'Library/MemoryMapLib/MemoryMapLib.c'):
        match, = re.findall(r'\{"XNU_RAM", (0x[0-9a-fA-F]+), (0x[0-9a-fA-F]+), AddMem, SYS_MEM, SYS_MEM_CAP, Conv, WRITE_BACK_XN\}', file.read_text())
        assert tuple(int(v,16) for v in match) == (FLOOR,LIMIT-FLOOR)
    source = (PLATFORM/'DarwinBoot/DarwinBoot.c').read_text()
    assert re.search(r'#define BLOCK_SIZE\s+SIZE_32MB\b', source)
    assert 'Kernel->Base & (BLOCK_SIZE - 1)' in source
    if kernel:
        sys.path.insert(0, str(ROOT/'upstream/kits/XnuPrelink'))
        from kc_image import Image
        base = min(s['va'] for s in Image(kernel.read_bytes()).segments)
        assert base % BLOCK == OFFSET and base + WINDOW < 1 << 64
    print(f'HES-W00 XNU_RAM [{FLOOR:#x},{LIMIT:#x}) nominal start {FLOOR+OFFSET:#x}, '
          f'{WINDOW>>20} MiB, static tail {LIMIT-FLOOR-OFFSET-WINDOW} bytes. UEFI exclusions still apply.')


if __name__ == '__main__':
    check_geometry(Path(sys.argv[1]) if len(sys.argv)>1 else None)
