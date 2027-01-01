"""HES daily release check. Writing a named image is an explicit one-shot option."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

from fastboot_lab import EXPECTED, ROOT
from watch190 import identify, locate, snapshot

IMAGE = 'HES-E9-4K-OD-EDGE-HWSCHED-Render-boot_a.img'
PAIR = ROOT / 'private/hes16/usb-fastboot-target.json'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def check_image(path, digest):
    with path.open('rb') as source:
        require(source.read(8) == b'ANDROID!', 'Invalid boot image')
        source.seek(0)
        require(hashlib.file_digest(source, 'sha256').hexdigest() == digest, 'Image digest mismatch')


def release(build, digest):
    require(re.fullmatch('[A-Za-z0-9]{6}', build) and re.fullmatch('[0-9a-f]{64}', digest),
            'Supply an exact daily build and SHA-256')
    folder = ROOT / 'private' / ('ufs-active.' + build)
    image = folder / 'release' / IMAGE
    require(image.resolve() == image and 0 < image.stat().st_size <= 0x6000000, 'Unexpected path or size')
    require((folder / 'status').read_text().strip() == 'verified', 'Unverified build')
    require('Read back boot image, guest APFS, launch jobs' in (folder / 'linked.txt').read_text(),
            'Missing release readback')
    require('HES landscape login' in (image.parent / 'preflight.txt').read_text(), 'Wrong display profile')
    require(digest + '  ' + IMAGE in (image.parent / 'SHA256SUMS').read_text().splitlines(),
            'Image missing from manifest')
    check_image(image, digest)
    # Do not trust historical 'verified' text alone. s8D7On passed that
    # self-consistency check but XNU rejected the missing volume roles.
    import hes_owner_check
    hes_owner_check.check_image(image)
    return image


def paired_bootloader(pair, read, usb):
    rows = [line.split() for line in read('devices').splitlines() if line.strip()]
    require(len(rows) == 1 and len(rows[0]) == 2 and rows[0][1] == 'fastboot', 'Ambiguous target')
    serial = rows[0][0]
    live = usb()
    require(hashlib.sha256(serial.encode()).hexdigest() == pair['serial_sha256']
            and locate(live, serial) == pair['port'], 'Paired device mismatch')
    found = identify(live, pair['port'])
    require(len(found) == 1 and found[0][:2] == (0x18d1, 0xd00d), 'Expected HES Fastboot')
    return serial, found[0][2]


def reattach_bootloader(entry, port):
    with tempfile.TemporaryDirectory() as tmp:
        helper = Path(tmp) / 'reattach'
        subprocess.run(['xcrun', 'clang', '-O2', '-Wno-deprecated-declarations',
                        Path(__file__).with_name('fastboot-reattach.c'), '-framework', 'IOKit',
                        '-framework', 'CoreFoundation', '-o', helper], check=True, timeout=20)
        subprocess.run([helper, str(entry), str(port)], check=True, timeout=8)


def device(pair, read, usb, *, before_boot_write=False):
    serial, _ = paired_bootloader(pair, read, usb)
    expected = dict(EXPECTED, unlocked='yes', **{'battery-soc-ok': 'yes', 'slot-unbootable:a': 'no'})
    info = {}
    for key in (*expected, 'partition-size:boot_a', 'slot-retry-count:a'):
        result = read('-s', serial, 'getvar', key)
        fields = re.findall('^' + re.escape(key) + r':[ \t]*(.*)$', result, re.M)
        require(len(fields) == 1, 'Missing or ambiguous ' + key)
        info[key] = fields[0].strip()
        if key in expected:
            require(info[key] == expected[key], 'Unexpected ' + key)
    require(int(info['partition-size:boot_a'], 0) == 0x6000000, 'Unexpected boot_a size')
    # On the paired canoe bootloader, writing boot_a itself refreshes its
    # retry count. A plain reboot does not. Never change the active slot.
    attempts = int(info['slot-retry-count:a'], 0)
    require(0 <= attempts <= 7, 'Invalid A-slot retry count')
    require(attempts or before_boot_write, 'No A-slot attempts remain')
    return serial, info


def flash_once(out, image, build, digest, *, fastboot_port=None, recover_link=False):
    pair = json.loads(PAIR.read_text())
    if fastboot_port is not None:
        # A dock can change the USB location. Scope the location to
        # this invocation only. The original serial digest and all
        # board/slot constraints apply both before and after the write.
        require(type(fastboot_port) is int and 0 < fastboot_port <= 0xffffffff,
                'Invalid Fastboot location')
        pair['port'] = fastboot_port
    fb = shutil.which('fastboot') or str(Path.home() / 'Downloads/platform-tools/fastboot')
    require(Path(fb).is_file(), 'Fastboot missing')
    require(not (out / 'flash-started').exists(), 'Already attempted')
    def read(*args):
        result = subprocess.run([fb, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=8, text=True)
        require(result.returncode == 0, 'Fastboot query failed')
        return result.stdout
    def run(log, argv, seconds):
        with (out / log).open('xb') as stream:
            result = subprocess.run(argv, stdout=stream, stderr=subprocess.STDOUT, timeout=seconds)
        require(result.returncode == 0, 'Check ' + str(out / log))
        return (out / log).read_text()
    found = identify(snapshot(), pair['port'])
    require(len(found) == 1, 'Paired USB port unavailable')
    if fastboot_port is not None:
        require(found[0][:2] == (0x18d1, 0xd00d), 'Explicit location must already be Fastboot')
    elif found[0][:2] == (0x1209, 1):
        run('fastboot.log', [sys.executable, '-B', str(Path(__file__).with_name('usb-fastboot.py')),
                             '--reboot', '--timeout', '120'], 155)
    else:
        require(found[0][:2] == (0x18d1, 0xd00d), 'Unexpected USB mode')
    if recover_link:
        previous = paired_bootloader(pair, read, snapshot)
    try:
        serial, info = device(pair, read, snapshot, before_boot_write=True)
    except subprocess.TimeoutExpired as error:
        # Only the read-only getvar phase can enter recovery. Never repeat
        # flash, reboot, or post-write checks after transport uncertainty.
        if not recover_link or error.cmd[1:4] != ['-s', previous[0], 'getvar']:
            raise
        require(paired_bootloader(pair, read, snapshot) == previous, 'Bootloader moved')
        require(not (out / 'flash-started').exists(), 'Already attempted')
        (out / 'link-recovery').touch(exist_ok=False)
        reattach_bootloader(previous[1], pair['port'])
        for _ in range(40):
            time.sleep(0.2)
            found = identify(snapshot(), pair['port'])
            if not found or found == [(0x18d1, 0xd00d, previous[1])]:
                continue
            require(len(found) == 1 and found[0][:2] == (0x18d1, 0xd00d), 'Unexpected USB mode')
            break
        else:
            raise ValueError('Bootloader did not re-enumerate')
        serial, info = device(pair, read, snapshot, before_boot_write=True)
    info.update(build=build, sha256=digest, bytes=image.stat().st_size, usb_port=pair['port'])
    with (out / 'check.json').open('x') as target:
        json.dump(info, target, indent=2)
    check_image(image, digest)
    (out / 'flash-started').touch(exist_ok=False)
    sent = run('flash.log', [fb, '-s', serial, 'flash', 'boot_a', str(image)], 110)
    require(len(re.findall(r"Writing 'boot_a'\s+OKAY", sent)) == 1, 'Write unconfirmed')
    # A failed post-write query must leave the tablet in Fastboot. The
    # image has already been written and must not be flashed again.
    after_serial, after = device(pair, read, snapshot)
    require(after_serial == serial, 'Device changed after boot_a write')
    with (out / 'after.json').open('x') as target:
        json.dump(after, target, indent=2)
    (out / 'reboot-started').touch(exist_ok=False)
    require('OKAY' in run('reboot.log', [fb, '-s', serial, 'reboot'], 30), 'Reboot unconfirmed')
    (out / 'rebooted').touch(exist_ok=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build')
    parser.add_argument('sha256')
    parser.add_argument('--flash-boot-a-and-reboot', action='store_true',
                        help='This invocation only. Reboot discards temporary Data.')
    parser.add_argument('--fastboot-port', type=lambda v: int(v, 0),
                        help='One-time USB location for the paired device already in Fastboot')
    parser.add_argument('--recover-query-timeout', action='store_true',
                        help='Allow one USB re-enumeration of the paired bootloader before a write')
    args = parser.parse_args()
    if args.fastboot_port is not None and not args.flash_boot_a_and_reboot:
        parser.error('--fastboot-port requires --flash-boot-a-and-reboot')
    if args.recover_query_timeout and not args.flash_boot_a_and_reboot:
        parser.error('--recover-query-timeout requires --flash-boot-a-and-reboot')
    os.umask(0o077)
    image = release(args.build, args.sha256)
    print(args.build, image.stat().st_size, 'verified', flush=True)
    if args.flash_boot_a_and_reboot:
        out = Path(tempfile.mkdtemp(prefix='boot-log.', dir=ROOT / 'private'))
        print(out.relative_to(ROOT), flush=True)
        flash_once(out, image, args.build, args.sha256, fastboot_port=args.fastboot_port,
                   recover_link=args.recover_query_timeout)
        print(args.build, 'boot_a OK, reboot OK')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        sys.exit(type(error).__name__ if isinstance(error, subprocess.SubprocessError) else str(error))
