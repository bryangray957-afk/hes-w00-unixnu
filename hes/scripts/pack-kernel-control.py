"""Repack an equal-sized desktop control kernel without rebuilding the login volume."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import tomllib

import hes_lzma


NAME = 'HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img'
PREFIX = 0x102000
CAPACITY = 0x2600000


def digest(data):
    return hashlib.sha256(data).hexdigest()


def get(fat, name):
    return subprocess.check_output(['mtype', '-i', fat, '::EFI/UniXNU/' + name])


def check_profile(kernel, goodix):
    names = set(subprocess.check_output(['xcrun', 'nm', kernel], text=True).split())
    for symbol in ('_hes_touch_boot', '_hes_touch_frame', '_hes_start_digitizer'):
        assert (symbol in names) == goodix, symbol
    assert {'_hes_ws_activity', '_hes_present_counts', '_hes_watchdog_exits',
            '_hes_ws_bsd', '_hes_ws_count'} <= names
    assert ('_hes_touch_stage' in names) == goodix


def repack(base, out, goodix):
    release = base / 'release'
    boot = (release / NAME).read_bytes()
    assert (release / 'preflight.txt').stat().st_size
    assert digest(boot) + '  ' + NAME in (release / 'SHA256SUMS').read_text().splitlines()
    assert len(boot) == PREFIX + CAPACITY and boot[:8] == b'ANDROID!'
    assert struct.unpack_from('<4I', boot, 8) == (0x2701000, 0, 0, 1584)
    assert struct.unpack_from('<I', boot, 40) == (4,) and boot[1580:1584] == bytes(4)
    assert boot[4152:4156] == b'ARMd'
    assert boot[4096:8192] == (base / 'hes-d121/shim.bin').read_bytes()
    assert boot[8192:PREFIX] == (base / 'hes-d121/fd.prefix').read_bytes()

    old = (base / 'd121-work/kernel.macho').read_bytes()
    new = (out / 'kernel.macho').read_bytes()
    report = json.loads((out / 'kernel.json').read_text())
    assert report['page_size'] == 4096 and report['mapping_complete']
    assert not report['missing'] and not report['stubbed']
    assert report['candidate_sha256'] == digest(new)
    assert len(old) == len(new) and old != new, 'requires a changed, equal-sized kernel'
    assert all(b'D121  E9' in k and (b'MARK THP CMR TWO SCANS\0' in k) == goodix
               for k in (old, new))
    check_profile(out / 'kernel.macho', goodix)
    assert not (out / 'release').exists(), 'refusing to replace a release'

    with tempfile.TemporaryDirectory(dir=out) as tmp:
        work = Path(tmp)
        packed, fat = work / 'packed', work / 'fat.img'
        packed.write_bytes(boot[PREFIX:])
        hes_lzma.decode(packed, fat)
        cfg = tomllib.loads(get(fat, 'unixnu.toml').decode())
        entry, = (e for e in cfg['entry'] if e['id'] == cfg['boot']['default'])
        assert entry['type'] == 'xnu' and entry['path'] == 'Payloads/kernel.macho'
        assert 'timebase-hz=24000000' in entry['args'].split()
        for key in ('hes-irq-trace','hes-preempt-trace'):
            assert [a for a in entry['args'].split() if a.partition('=')[0]==key]==([key+'=1'] if os.getenv('HES_APP_BASELINE')=='1' else [])
        assert get(fat, entry['path']) == old
        adt = get(fat, entry['path'] + '.adt')
        owner = (base / 'd121-work/owner-set.bin').read_bytes()
        assert owner.startswith(b'VerifiedRoot.OwnerBootSet.v1\0')
        assert hashlib.sha384(owner).digest() in adt and b'PackedRAMDisk' in adt

        # Keep FAT allocation, timestamps and all other payload bytes intact.
        # Refuse fragmented kernels, duplicate copies and embedded old digests.
        before = fat.read_bytes()
        offset = before.find(old)
        assert offset >= 0 and before.find(old, offset + 1) < 0
        for fn in (hashlib.sha256, hashlib.sha384, hashlib.sha512):
            h = fn(old)
            assert h.digest() not in before and h.hexdigest().encode() not in before
        with fat.open('r+b') as stream:
            stream.seek(offset)
            stream.write(new)
        assert get(fat, entry['path']) == new
        print(f'{base.name} -> {out.name}, kernel offset {offset}, compressing', flush=True)
        hes_lzma.encode(fat, packed)
        size = packed.stat().st_size
        assert size <= CAPACITY, f'packed FAT exceeds capacity by {size-CAPACITY} bytes'
        padded = packed.read_bytes().ljust(CAPACITY, b'\0')
        stage = work / 'release'
        stage.mkdir()
        image = stage / NAME
        image.write_bytes(boot[:PREFIX] + padded)
        candidate = image.read_bytes()
        assert len(candidate) == len(boot) and candidate[:PREFIX] == boot[:PREFIX]
        packed.write_bytes(candidate[PREFIX:])
        hes_lzma.decode(packed, fat)
        after = fat.read_bytes()
        end = offset + len(new)
        assert len(after) == len(before) and after[:offset] == before[:offset]
        assert after[end:] == before[end:] and after[offset:end] == new
        assert get(fat, entry['path']) == new
        (stage / 'SHA256SUMS').write_text(f'{digest(candidate)}  {NAME}\n')
        audit = dict(base=base.name, base_sha256=digest(boot), kernel_sha256=digest(new),
                     image_sha256=digest(candidate), kernel_offset=offset, goodix=goodix,
                     packed_bytes=size, free_bytes=CAPACITY-size, image_bytes=len(candidate),
                     prefix_unchanged=True, non_kernel_fat_unchanged=True)
        (stage / 'kernel-repack.json').write_text(json.dumps(audit, indent=2) + '\n')
        stage.rename(out / 'release')
        print(f'{out}/release/{NAME} verified, {CAPACITY-size} bytes free', flush=True)


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--goodix', action='store_true')
    args = parser.parse_args()
    os.umask(0o077)
    os.environ['HES_METAL'] = '1'
    repack(args.base, args.out, args.goodix)
