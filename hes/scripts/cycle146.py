"""One D146 cycle. Require expected SHA-256, one serial, boot_a only."""
import argparse
import fcntl
import hashlib
import os
import subprocess
import time
from fastboot_lab import ROOT, present, check


def retries(serial, call, *, allow_zero=False):
    def var(name):
        key = name + ':a'
        rows = call('-s', serial, 'getvar', key).splitlines()
        values = [line[len(key)+1:].strip() for line in rows if line.startswith(key+':')]
        if len(values) != 1:
            raise ValueError('missing or ambiguous ' + key)
        return values[0]
    if var('slot-successful') != 'no' or var('slot-unbootable') != 'no':
        raise ValueError('unexpected slot flags')
    n = int(var('slot-retry-count'), 0)
    if not (0 if allow_zero else 1) <= n <= 7:
        raise ValueError('invalid retry count')
    return n


def cycle(serial, digest, call):
    image = ROOT / 'private/hes-d146/hes-w00-d146-debug-v4.img'
    if hashlib.sha256(image.read_bytes()).hexdigest() != digest:
        raise ValueError('D146 checksum mismatch')
    if not present(serial, call):
        raise ValueError('target absent')
    check(serial, call)
    before = retries(serial, call)
    if before < 3:
        raise ValueError('reserve two attempts, stopping before flash')
    call('-s', serial, 'flash', 'boot_a', str(image))
    return reboot_and_verify(serial, before, call)


def repeat(serial, rounds, call):
    if rounds not in (1, 2):
        raise ValueError('expected one or two rounds')
    expected = None
    for i in range(rounds):
        if not present(serial, call):
            raise ValueError('target absent')
        check(serial, call)
        before = retries(serial, call)
        if before < 2 + rounds - i or (expected is not None and before != expected):
            raise ValueError('insufficient or changed retry count')
        print('round', i+1, 'of', rounds, flush=True)
        expected = reboot_and_verify(serial, before, call)


def reboot_and_verify(serial, before, call):
    call('-s', serial, 'reboot')
    start = time.monotonic()
    deadline = start + 105
    offline = False
    while time.monotonic() < deadline:
        online = present(serial, call)
        if not online and not offline:
            offline = True
            print('offline', time.time(), flush=True)
        elif online and offline:
            online_at = time.monotonic() - start
            for _ in range(2):
                time.sleep(1)
                if not present(serial, call):
                    raise ValueError('unstable return')
                check(serial, call)
            after = retries(serial, call)
            elapsed = time.monotonic() - start
            print('Fastboot returned', online_at, 'verified', elapsed, 'retries', before, after, flush=True)
            if online_at < 26 or elapsed > 105:
                raise ValueError(f'Fastboot return timing outside range ({online_at:.2f}s, verified {elapsed:.2f}s)')
            if after != before - 1:
                raise ValueError(f'Fastboot return verified, stopping on retry count {before} -> {after}, expected {before-1}')
            return after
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
