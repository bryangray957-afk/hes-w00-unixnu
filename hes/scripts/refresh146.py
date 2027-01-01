"""Explicit D146 retest with KBL counter reset and B -> A before each boot."""
import argparse
import hashlib
import fcntl
import os
import subprocess
from cycle146 import ROOT, fastboot, retries, reboot_and_verify
from fastboot_lab import check, present


def shell(serial, command):
    base = ['adb', '-s', serial]
    if command == 'help':
        subprocess.run(base + ['wait-for-device'], timeout=10, check=True)
    return subprocess.check_output(base + ['shell', '-T', command], text=True, timeout=8)


def state(serial, fb):
    if not present(serial, fb):
        raise ValueError('missing target')
    check(serial, fb)
    return retries(serial, fb, allow_zero=True)


def run(serial, rounds, fb=fastboot, adb=shell, *, d147_sha256=None, d148_sha256=None, d149_sha256=None, d150_sha256=None, d151_sha256=None, d152_sha256=None, d153_sha256=None, d154_sha256=None,d155_sha256=None,d156_sha256=None,d157_sha256=None,d159_sha256=None,d164_sha256=None,d165_sha256=None,d166_sha256=None,d167_sha256=None,d168_sha256=None,d169_sha256=None,d170_sha256=None,d171_sha256=None,d172_sha256=None,d173_sha256=None,d174_sha256=None,d175_sha256=None,d176_sha256=None,d177_sha256=None,d178_sha256=None,d179_sha256=None,d180_sha256=None,d181_sha256=None,d182_sha256=None,d183_sha256=None,d184_sha256=None,d185_sha256=None,d186_sha256=None,d187_sha256=None,d188_sha256=None,d189_sha256=None,d190_sha256=None,d191_sha256=None,d192_sha256=None,d193_sha256=None,d194_sha256=None,d195_sha256=None,d196_sha256=None,d197_sha256=None,d198_sha256=None,d199_sha256=None,d200_sha256=None,d201_sha256=None,d202_sha256=None):
    selected = [(rev, sha) for rev, sha in ((147,d147_sha256),(148,d148_sha256),(149,d149_sha256),(150,d150_sha256),(151,d151_sha256),(152,d152_sha256),(153,d153_sha256),(154,d154_sha256),(155,d155_sha256),(156,d156_sha256),(157,d157_sha256),(159,d159_sha256),(164,d164_sha256),(165,d165_sha256),(166,d166_sha256),(167,d167_sha256),(168,d168_sha256),(169,d169_sha256),(170,d170_sha256),(171,d171_sha256),(172,d172_sha256),(173,d173_sha256),(174,d174_sha256),(175,d175_sha256),(176,d176_sha256),(177,d177_sha256),(178,d178_sha256),(179,d179_sha256),(180,d180_sha256),(181,d181_sha256),(182,d182_sha256),(183,d183_sha256),(184,d184_sha256),(185,d185_sha256),(186,d186_sha256),(187,d187_sha256),(188,d188_sha256),(189,d189_sha256),(190,d190_sha256),(191,d191_sha256),(192,d192_sha256),(193,d193_sha256),(194,d194_sha256),(195,d195_sha256),(196,d196_sha256),(197,d197_sha256),(198,d198_sha256),(199,d199_sha256),(200,d200_sha256),(201,d201_sha256),(202,d202_sha256)) if sha is not None]
    if len(selected)>1:
        raise ValueError('choose one image')
    rev, digest = selected[0] if selected else (None, None)
    if digest is not None:
        image = ROOT / f'private/hes-d{rev}/hes-w00-d{rev}-debug-v4.img'
        if rounds != 1 or hashlib.sha256(image.read_bytes()).hexdigest() != digest:
            raise ValueError(f'D{rev} requires one round and the expected checksum')
    if rounds not in (1, 2):
        raise ValueError('invalid round count')
    expected = None
    for i in range(rounds):
        before = state(serial, fb)
        print('round', i+1, 'initial retries', before, flush=True)
        if expected is not None and before != expected:
            raise ValueError('retry count changed between rounds')
        fb('-s', serial, 'oem', 'kbladb')
        if 'KBL native VFS' not in adb(serial, 'help'):
            raise ValueError('KBL identity missing')
        for n in range(3):
            if adb(serial, 'clear errorcount').strip() != 'KBL-owned errorcount cleared and verified':
                raise ValueError('clear not verified')
            print('clear verified', n+1, flush=True)
        if state(serial, fb) != before:
            raise ValueError('slot count changed during KBL clear')
        try:
            fb('-s', serial, 'set_active', 'b')
        finally:
            # A lost reply can still mean B became active.
            fb('-s', serial, 'set_active', 'a')
        ready = state(serial, fb)
        if ready != 7:
            raise ValueError('slot refresh not verified')
        if digest is not None:
            if hashlib.sha256(image.read_bytes()).hexdigest() != digest:
                raise ValueError(f'D{rev} image changed')
            fb('-s', serial, 'flash', 'boot_a', str(image))
        expected = reboot_and_verify(serial, ready, fb)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--rounds', type=int, choices=(1, 2), default=1)
    parser.add_argument('--flash-d147-sha256', help='flash D147 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d148-sha256', help='flash D148 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d149-sha256', help='flash D149 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d150-sha256', help='flash D150 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d151-sha256', help='flash D151 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d152-sha256', help='flash D152 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d153-sha256', help='flash D153 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d154-sha256', help='flash D154 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d155-sha256', help='flash D155 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d156-sha256', help='flash D156 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d157-sha256', help='flash D157 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d159-sha256', help='flash D159 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d164-sha256', help='flash D164 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d165-sha256', help='flash D165 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d166-sha256', help='flash D166 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d167-sha256', help='flash D167 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d168-sha256', help='flash D168 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d169-sha256', help='flash D169 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d170-sha256', help='flash D170 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d171-sha256', help='flash D171 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d172-sha256', help='flash D172 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d173-sha256', help='flash D173 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d174-sha256', help='flash D174 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d175-sha256', help='flash D175 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d176-sha256', help='flash D176 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d177-sha256', help='flash D177 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d178-sha256', help='flash D178 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d179-sha256', help='flash D179 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d180-sha256', help='flash D180 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d181-sha256', help='flash D181 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d182-sha256', help='flash D182 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d183-sha256', help='flash D183 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d184-sha256', help='flash D184 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d185-sha256', help='flash D185 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d186-sha256', help='flash D186 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d187-sha256', help='flash D187 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d188-sha256', help='flash D188 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d189-sha256', help='flash D189 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d190-sha256', help='flash D190 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d191-sha256', help='flash D191 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d192-sha256', help='flash D192 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d193-sha256', help='flash D193 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d194-sha256', help='flash D194 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d195-sha256', help='flash D195 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d196-sha256', help='flash D196 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d197-sha256', help='flash D197 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d198-sha256', help='flash D198 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d199-sha256', help='flash D199 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d200-sha256', help='flash D200 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d201-sha256', help='flash D201 once after refresh, requires exact SHA256')
    parser.add_argument('--flash-d202-sha256', help='flash D202 once after refresh, requires exact SHA256')
    args = parser.parse_args()
    os.umask(0o077)
    folder = ROOT / 'private/fastboot-lab'
    folder.mkdir(exist_ok=True)
    with (folder / 'lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        run(args.serial, args.rounds, d147_sha256=args.flash_d147_sha256, d148_sha256=args.flash_d148_sha256, d149_sha256=args.flash_d149_sha256, d150_sha256=args.flash_d150_sha256, d151_sha256=args.flash_d151_sha256, d152_sha256=args.flash_d152_sha256, d153_sha256=args.flash_d153_sha256, d154_sha256=args.flash_d154_sha256,d155_sha256=args.flash_d155_sha256,d156_sha256=args.flash_d156_sha256,d157_sha256=args.flash_d157_sha256,d159_sha256=args.flash_d159_sha256,d164_sha256=args.flash_d164_sha256,d165_sha256=args.flash_d165_sha256,d166_sha256=args.flash_d166_sha256,d167_sha256=args.flash_d167_sha256,d168_sha256=args.flash_d168_sha256,d169_sha256=args.flash_d169_sha256,d170_sha256=args.flash_d170_sha256,d171_sha256=args.flash_d171_sha256,d172_sha256=args.flash_d172_sha256,d173_sha256=args.flash_d173_sha256,d174_sha256=args.flash_d174_sha256,d175_sha256=args.flash_d175_sha256,d176_sha256=args.flash_d176_sha256,d177_sha256=args.flash_d177_sha256,d178_sha256=args.flash_d178_sha256,d179_sha256=args.flash_d179_sha256,d180_sha256=args.flash_d180_sha256,d181_sha256=args.flash_d181_sha256,d182_sha256=args.flash_d182_sha256,d183_sha256=args.flash_d183_sha256,d184_sha256=args.flash_d184_sha256,d185_sha256=args.flash_d185_sha256,d186_sha256=args.flash_d186_sha256,d187_sha256=args.flash_d187_sha256,d188_sha256=args.flash_d188_sha256,d189_sha256=args.flash_d189_sha256,d190_sha256=args.flash_d190_sha256,d191_sha256=args.flash_d191_sha256,d192_sha256=args.flash_d192_sha256,d193_sha256=args.flash_d193_sha256,d194_sha256=args.flash_d194_sha256,d195_sha256=args.flash_d195_sha256,d196_sha256=args.flash_d196_sha256,d197_sha256=args.flash_d197_sha256,d198_sha256=args.flash_d198_sha256,d199_sha256=args.flash_d199_sha256,d200_sha256=args.flash_d200_sha256,d201_sha256=args.flash_d201_sha256,d202_sha256=args.flash_d202_sha256)
