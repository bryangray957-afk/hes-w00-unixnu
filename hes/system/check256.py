"""HES-W00 read-only storage measurements for the 256 GiB proposal.

Run with Android booted. Output is an observation, never a write authorization.
Do not save raw decrypted filesystem blocks or device-mapper encryption keys.
"""
import os
import json
import re
import subprocess
from datetime import datetime, timezone
from struct import unpack_from
from zlib import crc32

import plan256 as plan

ADB = ['adb', '-s', os.environ['ANDROID_SERIAL'], 'exec-out']
B = plan.B
MAGIC = 0xf2f52010


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(cmd):
    return subprocess.check_output(ADB + [cmd], timeout=30)


def info(cmd):
    return read(cmd).decode().strip()


def blocks(dev, lba, count=1):
    data = read(f'busybox dd if=/dev/block/{dev} bs={B} skip={lba} count={count} iflag=direct 2>/dev/null')
    require(len(data) == count * B, f'short direct read {dev} {lba}')
    return data


def verify_gpt():
    require(info('cat /sys/class/block/sda/queue/logical_block_size') == str(B), 'sector size')
    require(info('cat /sys/class/block/sda/size') == '997097472', 'disk size')
    require(plan.simulate(0) == plan.simulate(1), 'simulation disagreement')
    for lba, count, name in [(0, 1, 'mbr'), (1, 1, 'primary_header'), (2, 2, 'primary_entries'),
                             (124636672, 2, 'backup_entries'), (124637183, 1, 'backup_header')]:
        saved = (plan.root / f'gpt_sda_{name}.bin').read_bytes()
        require(blocks('sda', lba, count) == saved, 'GPT mismatch ' + name)
    for lba in [4, 124636674]:
        require(blocks('sda', lba, 2) == bytes(2 * B), 'reserved bytes in use')


def verify_crc(data, offset):
    require(0 <= offset <= len(data) - 4, 'invalid checksum offset')
    actual = crc32(data[:offset] + data[offset+4:], MAGIC ^ 0xffffffff) ^ 0xffffffff
    require(actual == unpack_from('<I', data, offset)[0], 'F2FS CRC mismatch')


def checkpoint(dev, first, per_seg):
    head = blocks(dev, first)
    version, capacity, valid = unpack_from('<QQQ', head)
    flags, count = unpack_from('<II', head, 132)
    require(2 < count <= per_seg, 'checkpoint length')
    for page in (head, blocks(dev, first + count - 1)):
        offset = unpack_from('<I', page, 164)[0]
        require(offset >= 192, 'checkpoint CRC offset')
        verify_crc(page, offset)
        require(unpack_from('<Q', page)[0] == version, 'checkpoint changed, resample')
    return dict(version=version, flags=hex(flags), user_blocks=capacity, valid_blocks=valid)


def occupancy(raw, total, keep, per_seg):
    # Reject partial transfers, skipped rows and truncated or duplicate entries.
    lines = raw.decode().splitlines()
    require(lines[0] == 'format: segment_type|valid_blocks', 'unknown segment_info')
    counts = []
    for line in lines[2:]:
        row, values = line.split(None, 1)
        require(int(row) == len(counts), 'segment sequence')
        items = re.findall(r'[0-5]\|\s*(\d+)', values)
        require(len(items) == min(10, total-len(counts)), 'segment row length')
        counts.extend(map(int, items))
    require(len(counts) == total and max(counts) <= per_seg, 'segment count')
    tail = counts[keep:]
    return dict(total_segments=total, tail_segments=len(tail),
                tail_used_segments=sum(bool(n) for n in tail),
                tail_valid_bytes=B * sum(tail), total_valid_bytes=B * sum(counts))


def measure():
    require(info('getprop ro.product.model') == 'HES-W00' and info('id -u') == '0', 'wrong device or permissions')
    require(info('getprop sys.boot_completed') == '1', 'Android not ready')
    require(info('getprop ro.boot.slot_suffix') == '_a', 'slot changed')
    verify_gpt()
    mount = info("grep ' /data ' /proc/mounts").split()
    require(mount[1:3] == ['/data','f2fs'] and re.fullmatch('/dev/block/dm-[0-9]+',mount[0]), 'data mount')
    dev = mount[0].split('/')[-1]
    origin = 'sda63'
    require(info('readlink -f /dev/block/by-name/userdata') == '/dev/block/'+origin, 'userdata origin')
    slaves = set(info(f'ls /sys/class/block/{dev}/slaves').split())
    require('ramcache' in slaves and len(slaves) == 2, 'cache chain changed')
    crypt = (slaves - {'ramcache'}).pop()
    require(re.fullmatch('dm-[0-9]+',crypt) and info(f'ls /sys/class/block/{crypt}/slaves') == origin, 'origin changed')
    old = 124619264 - 4573184
    target = plan.start - 4573184
    for node in (dev, crypt, origin):
        require(int(info(f'cat /sys/class/block/{node}/size')) == old*8, 'mapping size')
    mapped = {}
    number = info('/system/bin/cat /sys/class/block/sda63/dev')
    for name in ['preload','vbmeta_preload']:
        table = info('dmctl table ' + name).splitlines()
        row = re.fullmatch(r'0-(\d+): linear, (\d+:\d+) (\d+)',table[-1])
        require(len(table)==2 and row and row[2] == number, 'unexpected mapping '+name)
        end = int(row[3]) + int(row[1])
        require(end <= target*8, 'mapping past proposed boundary')
        mapped[name] = [int(row[3])*512, end*512]
    raw = blocks(dev, 0, 2)
    sb = raw[1024:B]
    require(sb == raw[B+1024:], 'superblock disagreement')
    require(unpack_from('<I',sb)[0] == MAGIC and unpack_from('<I',sb,32)[0] == 3068, 'superblock format')
    verify_crc(sb,3068)
    log_block, log_seg, segs_sec = unpack_from('<III',sb,16)
    require((log_block,log_seg,segs_sec)==(12,9,1), 'unexpected F2FS geometry')
    per_seg = 1 << log_seg
    size, sections = unpack_from('<QI',sb,36)
    total, _, cp = unpack_from('<III',sb,68)
    main = unpack_from('<I',sb,92)[0]
    require(size == old and total == sections and main + per_seg*total == old, 'filesystem end')
    require(target % per_seg == 0 and target > main, 'target alignment')
    packs = [checkpoint(dev, cp+i*per_seg, per_seg) for i in range(2)]
    latest = max(packs,key=lambda p:p['version'])
    require(not int(latest['flags'],16) & 0x7818, 'checkpoint needs investigation')
    require(latest['valid_blocks'] + plan.cut < latest['user_blocks'], 'insufficient capacity')
    usage = occupancy(read(f'cat /proc/fs/f2fs/{dev}/segment_info'), total, (target-main)//per_seg, per_seg)
    return dict(observed_utc=datetime.now(timezone.utc).isoformat(), read_only=True,
                gpt_matches_backup=True, cache='ramcache', mapped_byte_ranges_end_exclusive=mapped,
                current_bytes=old*B, proposed_bytes=target*B, checkpoints=packs, **usage)


if __name__ == '__main__':
    print(json.dumps(measure(), indent=2))
