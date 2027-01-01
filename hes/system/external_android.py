"""HES M6sKO1. Validate the specific Android block range. Device reads only."""
import hashlib
import json
import re
import subprocess
from pathlib import Path

from check_external import start, end, size, layout
from store_collect import ADB, DEVICE, EXPECTED, GUARD, adb, gpt, read, run, image, B
from verify_root import require, work

BASE = work.parent / 'ufs-active.M6sKO1'
SIDE = BASE / 'external/hes-data.bin'
BOOT = BASE / 'release/HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img'
BOOT_HASH = '1a5b565ebcf5c811af24f978b0157b053863ed8db71dbc7fa359e877f30507d3'
SIDE_HASH = '748b039316d268dfb1a8b31d66445881c5bfbdfe4f86a4363cec44580a14f961'
ZERO_HASH = 'e3ea10c0573f9ebd141a6cc55f106b1854fc15c98ea9fe71b8243776fa694aa1'
CHUNK = 1024

def unique():
    rows = subprocess.check_output(['adb', 'devices'], timeout=6, text=True)
    require([r.split() for r in rows.splitlines()[1:] if r.strip()] == [[ADB[2], 'device']], 'ADB identity')

def local():
    report = layout()
    require(report['lba'] == [62753280, 62768592] and end-start == 15312 and
            start*B == 20 << 30 and size == (end-start)*B, 'range drift')
    for p, n, digest in [(SIDE, size, SIDE_HASH), (BOOT, 40902656, BOOT_HASH)]:
        require(p.resolve() == p and p.is_file() and p.stat().st_size == n and
                not p.stat().st_mode & 0o077, 'build file or permission changed')
        with p.open('rb') as f:
            require(hashlib.file_digest(f, 'sha256').hexdigest() == digest, 'release digest')
    return report

def guard(send):
    fields = send(GUARD).decode('ascii').splitlines()
    require(fields[:-2] == EXPECTED and fields[-1] == 'checked' and
            re.fullmatch('[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}', fields[-2]), 'identity or active mapping')
    require(send('getprop ro.boot.slot_suffix; getprop sys.boot_completed').splitlines() == [b'_a', b'1'], 'Android session')
    primary = read(send, '/dev/block/sda', 0, 6)
    backup = read(send, '/dev/block/sda', 124636672, 512)
    gpt(primary, backup)
    saved = run / 'postboot'
    require(primary == (saved / 'new-primary.bin').read_bytes(), 'primary GPT')
    ref = (saved / 'new-backup.bin').read_bytes()
    # This 2 MiB capture spans a reserved gap between the 4-block table
    # and the final GPT header. Only 16 bytes in that gap vary on this unit.
    gap = 505*B
    require(backup[:gap] == ref[:gap] and backup[gap+16:] == ref[gap+16:], 'backup GPT or adjacent sectors')
    with image.open('rb') as f:
        header = f.read(B)
    require(header[:8] == b'SHNGROOT' and hashlib.sha256(header[:4064]).digest() == header[4064:]
            and read(send, DEVICE, 0, 1) == header, 'root header')
    return fields[-2], hashlib.sha256(backup).digest()

def page_read(send, off, count):
    require(type(off) is int and type(count) is int and 0 < count <= CHUNK
            and start <= off < off + count <= end, 'outside M6sKO1')
    page = send(f'busybox dd if={DEVICE} bs=4096 skip={off} count={count} iflag=direct')
    require(len(page) == count*B, 'short target read')
    return page

def compare(send, session, expected=None, backup=None):
    require(guard(send) == session, 'session changed before read')
    require(expected is None or (len(expected) == size and hashlib.sha256(expected).hexdigest() == SIDE_HASH),
            'invalid readback reference')
    require(expected is None or backup is None, 'only back up a verified zero range')
    digest = hashlib.sha256()
    for off in range(start, end, CHUNK):
        n = min(CHUNK, end-off)
        block = page_read(send, off, n)
        base = (off-start)*B
        want = bytes(n*B) if expected is None else expected[base:base+n*B]
        require(block == want, 'nonzero target' if expected is None else 'sidecar readback mismatch')
        digest.update(block)
        if backup is not None:
            backup.write(block)
    require(guard(send) == session, 'session changed during read')
    result = digest.hexdigest()
    require(result == (ZERO_HASH if expected is None else SIDE_HASH), 'window digest')
    return result

if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--read', choices=('zero', 'installed'))
    mode = parser.parse_args().read
    report = local()
    if mode:
        unique()
        session = guard(adb)
        report['device_sha256'] = compare(adb, session, SIDE.read_bytes() if mode == 'installed' else None)
        report['checked'] = mode
    print(json.dumps(report))
