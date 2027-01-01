"""Retest an already installed D146 without flashing or changing slots."""
import argparse
import fcntl
import os
from cycle146 import ROOT, fastboot, repeat

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--rounds', type=int, choices=(1, 2), default=1)
    args = parser.parse_args()
    os.umask(0o077)
    folder = ROOT / 'private/fastboot-lab'
    folder.mkdir(exist_ok=True)
    with (folder / 'lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        repeat(args.serial, args.rounds, fastboot)
