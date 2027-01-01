"""One D145 cycle. Require expected SHA-256, one serial, boot_a only."""
import argparse
import fcntl
import hashlib
import os
import subprocess
import time
from fastboot_lab import ROOT, present, check


def cycle(serial, digest, call):
    image = ROOT / 'private/hes-d145/hes-w00-d145-debug-v4.img'
    if hashlib.sha256(image.read_bytes()).hexdigest() != digest:
        raise ValueError('D145 checksum mismatch')
    target = int((ROOT / 'private/d145-work/display/rtc-target').read_text())
    if not present(serial, call):
        raise ValueError('target absent')
    check(serial, call)
    if not 40 <= target - time.time() <= 180:
        raise ValueError('rebuild for a fresh RTC window')
    call('-s', serial, 'flash', 'boot_a', str(image))
    call('-s', serial, 'reboot')
    deadline = time.monotonic() + 220
    offline = False
    while time.monotonic() < deadline:
        online = present(serial, call)
        if not online and not offline:
            offline = True
            print('offline', time.time(), flush=True)
        elif online and offline:
            for _ in range(2):
                time.sleep(1)
                if not present(serial, call):
                    raise ValueError('unstable return')
                check(serial, call)
            print('verified return', time.time(), 'target', target, flush=True)
            return
        time.sleep(.5)
    raise TimeoutError('no verified return')


def fastboot(*args):
    # Never kill an in-progress flash on a generic polling deadline.
    result = subprocess.run(['fastboot', *args], capture_output=True, text=True,
                            timeout=None if 'flash' in args else 6)
    if args != ('devices',) or result.returncode:
        print(time.time(), args, result.stdout, result.stderr, flush=True)
    result.check_returncode()
    return result.stdout + result.stderr


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--sha256', required=True)
    args = parser.parse_args()
    os.umask(0o077)
    folder = ROOT / 'private/fastboot-lab'
    folder.mkdir(exist_ok=True)
    with (folder / 'lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        cycle(args.serial, args.sha256, fastboot)
