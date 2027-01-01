"""Validate a daily release against the HES-W00 direct-boot build."""
from pathlib import Path
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import tomllib
import hes_lzma
from hes_persona_adt import parse

if not __debug__:
    raise SystemExit('Requires assertions')
root = Path(__file__).resolve().parents[2]
name = 'HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img'
alb = sys.argv[1:2] == ['--alb']
tag = 'aLbAJf' if alb else 'YkNyaZ'
old = (root / f'private/ufs-active.{tag}/release' / name).read_bytes()
assert hashlib.sha256(old).hexdigest() == ('f8195ea2d6a10716a8f78186e4945af937a9f63ad99178e06daf2cbd86ebdb75' if alb else 'b89235e905c03c9e4bfa5094fdcf45a6035354085089ce73ffa223a5f310b906')
if alb and len(sys.argv)==2:
    print(tag, 'reference SHA-256 OK')
    sys.exit(0)
build = Path(sys.argv[2 if alb else 1]).resolve()
if alb and os.getenv('HES_EDGE_INPUT')=='1':
    name=name.replace('-SMP-','-EDGE-')
current = (build / 'release' / name).read_bytes()
digest = hashlib.sha256(current).hexdigest()
assert f'{digest}  {name}' in (build / 'release/SHA256SUMS').read_text().splitlines()
size = hes_lzma.stored_bytes(True)
assert len(current) == 0x102000 + size
# Only the Android kernel length, ARM64 Image length and three MOV immediates
# for the copy length, overlap guard and FAT length may differ through entry.
prefix = bytearray(old[:8192])
struct.pack_into('<I', prefix, 8, len(current) - 4096)
struct.pack_into('<Q', prefix, 4112, len(current) - 4096)
for address, register, value in ((68, 5, size+0x100000), (92, 8, 0xab000000+size), (144, 6, size)):
    struct.pack_into('<I', prefix, 4096+address, 0xd2a00000 | ((value >> 16) << 5) | register)
assert current[:8192] == prefix, 'unexpected change to direct entry'
print(tag, 'v4 header and direct entry match except lengths and copy boundaries')

def read(boot, tmp):
    (tmp/'packed').write_bytes(boot[0x102000:])
    assert boot[0x102000:0x102008] == hes_lzma.MAGIC
    hes_lzma.decode(tmp/'packed', tmp/'fat')
    def get(path):
        return subprocess.check_output(['mtype','-i',tmp/'fat','::EFI/UniXNU/'+path])
    config = tomllib.loads(get('unixnu.toml').decode())
    tree = parse(get('Payloads/kernel.macho.adt'))
    return config, tree

with tempfile.TemporaryDirectory(dir=build) as work:
    ref, orig = read(old, Path(work))
    cfg, tree = read(current, Path(work))
    assert cfg['boot'] == ref['boot'] == dict(default='xnu', timeout=1)
    entry, = [e for e in cfg['entry'] if e['id']=='xnu']
    import hes_hygiene
    trace=hes_hygiene.tracing()
    hes_hygiene.verify_tree(entry['args'].split(),tree,os.getenv('HES_EDGE_INPUT')=='1',trace)
    # Normalize only the known reference's obsolete timing flags before
    # comparing the rest of the entry exactly, including ordering.
    old_entry,=[e for e in ref['entry'] if e['id']=='xnu']
    reference=old_entry['args'].split()
    assert reference.count('validation_disables=0x11040')==1
    reference[reference.index('validation_disables=0x11040')]=hes_hygiene.mask(trace)
    if not trace:
        for token in ('hes-preempt-trace=1','hes-irq-trace=1','ml-timeout-interrupt-masked-b=8000000000'):
            assert reference.count(token)==1
            reference.remove(token)
    old_entry['args']=' '.join(reference)
    video = os.getenv('HES_VIDEO')=='1'
    assert [arg for arg in entry['args'].split() if arg.startswith('hesvideo=')]==(['hesvideo=1'] if video else [])
    if video:
        assert entry['args'].startswith('hesvideo=1 memory-outside=0 ')
        entry['args'] = entry['args'].removeprefix('hesvideo=1 ')
        print('HES packed default entry requests Iris VPU, single hesvideo=1 OK')
    assert entry['args'].startswith('memory-outside=0 ')
    entry['args'] = entry['args'].removeprefix('memory-outside=0 ')
    if alb:
        original, = [e for e in ref['entry'] if e['id']=='xnu']
        args = original['args'].split()
        assert args.count('hes-ca-wake=1') == 1
        args.remove('hes-ca-wake=1')
        if os.getenv('HES_VM16K')=='1':
            from hes_high_ram import KMEM_ARGS, check_budget_args
            assert args.count('cs-lazy=1')==1
            args.remove('cs-lazy=1')
            assert args.count('vm_compression_limit=1048576')==1
            args[args.index('vm_compression_limit=1048576')]=KMEM_ARGS[0]
            check_budget_args(entry['args'].split())
            print('16 KiB VM pages, 4 GiB compressor limit and standard validation verified')
        assert args.count('timebase-hz=24000000')==1
        assert tree['defaults',]['hes-idle-smp']==struct.pack('<I',1)
        assert tree['defaults',]['kern.maxvnodes']==struct.pack('<I',65536)
        if os.getenv('HES_EDGE_INPUT')=='1':
            assert args.count('smp=1')==1 and not any(a.startswith('armcpu-edge=') for a in args)
            if trace:
                assert args.count('hes-preempt-trace=1')==1
                args.remove('hes-preempt-trace=1')
                assert tree['defaults',]['hes-preempt-trace']==struct.pack('<I',1)
            args.insert(args.index('armcpu-spi-ipi=1'),'armcpu-edge=1')
            if os.getenv('HES_C4')=='1':
                args.remove('armcpu-spi-ipi=1')
            for i in range(8):
                props,=[v for k,v in tree.items() if k and k[-1]==f'cpu{i}']
                assert props['cluster-type']==struct.pack('<I',ord('E' if i<6 else 'P'))
                assert props['reg']==struct.pack('<I',i*256 if i<6 else 65536+(i-6)*256)
            print('Edge CPU initialization and packed E0-E5 / P6-P7 affinity verified')
        for flag,option,after in (('HES_DESKTOP_POOL','ca-free-wakeup=1','ca-triple-buffer=1'),
                                  ('HES_UFS_DATA','hes-data=2','hes-hwsched=2')):
            if os.getenv(flag)=='1':
                assert args.count(after)==1 and option not in args
                args.insert(args.index(after)+1,option)
        assert not any(a.partition('=')[0] in ('data-reset','data-persist','native-ufs-root-writes')
                       for a in entry['args'].split())
        original['args'] = ' '.join(args)
        assert {'ca-triple-buffer=1','vsync-fixed=1'} <= set(args)
        print('Experimental early wake omitted, fixed refresh and triple buffering retained')
    if os.getenv('HES_REUSE_M6')=='1':
        # Both direct-boot profiles enter build-fast-present.sh in a subprocess.
        # Pin the two replacement tokens and their position independently.
        baseline, = [e for e in ref['entry'] if e['id']=='xnu']
        expected = baseline['args'].split()
        legacy='offline-legacy-cpu-present=1'
        assert expected.count(legacy)==1
        assert not any(a.partition('=')[0] in ('hret','vmm-hide') for a in expected)
        at=expected.index(legacy)
        expected[at:at+1]=['hret=1','vmm-hide=bluetoothd']
        baseline['args']=' '.join(expected)
    assert cfg == ref, 'unexpected change to direct boot configuration'
    if os.getenv('HES_REUSE_M6')=='1':
        print('HES physical UART routing, exact bluetoothd selection and retirement args OK')
    added={('arm-io','wlan'), ('arm-io','bluetooth')}
    if not trace:added.add(hes_hygiene.NODE)
    assert tree.keys() - orig.keys() == added
    assert orig.keys() <= tree.keys()
    kept = tree['chosen',]['darwinboot-memory-outside-kept']
    assert kept == struct.pack('<4Q', 0xafd00000,0x70000,0xb0000000,0x8000000)
    print(tag, 'boot options compared, memory-outside=0, WLAN and Bluetooth nodes and reserved DMA verified')
print(tag, 'daily checked', digest)
