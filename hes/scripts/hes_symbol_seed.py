"""Opt-in, temporary HES Data variant. Keep the original 28-job disk immutable."""
import hashlib
import os
from pathlib import Path
import plistlib
import runpy
import stat
import tempfile

BASE_SHA = '388ffd7860c766ceec9834f277a9f7e47247a1b74c29dc5784112f2d37df68d6'
JOB = 'com.apple.coresymbolicationd'
POLICY = Path('private/var/db/com.apple.xpc.launchd/disabled.plist')
OPTIONS = ['-imagekey', 'diskimage-class=CRawDiskImage', '-owners']


def checked_file(path):
    assert path.is_file() and path.resolve() == path
    sha = hashlib.sha256(path.read_bytes()).hexdigest()
    assert sha == path.with_suffix('.sha256').read_text().strip()
    return sha


def read_policy(mount):
    policy = mount / POLICY
    marker = policy.with_name('disabled.migrated')
    for path in (policy, marker):
        info = path.lstat()
        assert path.resolve() == path and info.st_nlink == 1
        assert (info.st_uid, info.st_gid, info.st_mode) == (0, 0, stat.S_IFREG | 0o644)
    assert not marker.read_bytes()
    return plistlib.loads(policy.read_bytes())


def variant(original):
    assert isinstance(original, dict) and len(original) == 28
    assert JOB not in original and all(value is True for value in original.values())
    return {**original, JOB: True}


def prepare(*, verify_only=False):
    if not __debug__:
        raise SystemExit('run without -O')
    h = runpy.run_path(str(Path(__file__).with_name('prepare-od16.py')))
    base = h['out'].with_name('data-hes-bootjobs28.dbr')
    target = base.with_name('data-hes-symbol29.dbr')
    digest = target.with_suffix('.sha256')
    assert checked_file(base) == BASE_SHA
    create = not verify_only and not target.exists() and not digest.exists()
    if not create:
        checked_file(target)
    with tempfile.TemporaryDirectory(dir=base.parent) as tmp:
        raw = Path(tmp) / 'copy.raw'
        h['expand'](base, raw)
        with h['mount'](raw, OPTIONS + ['on', '-readonly']) as m:
            original = read_policy(m)
            expected = variant(original)
        candidate = target
        if create:
            # Create both launchd files in one transaction on the same quiet
            # base as the desktop control, avoiding a second APFS rewrite.
            source = base.with_name('data-hes-quiet.dbr')
            assert checked_file(source) == 'ef5744c1bcdc70a8f45180d3121094f904f037b7cfd71b0b419f4386f084b021'
            candidate = Path(tmp) / 'new.dbr'
            generate = runpy.run_path(str(Path(__file__).with_name('prepare-hes-bootjobs.py')))['generate']
            generate(source, candidate, expected)
            checked_file(candidate)
        check = Path(tmp) / 'verify.raw'
        h['expand'](candidate, check)
        with h['mount'](check, OPTIONS + ['on', '-readonly']) as m:
            actual = read_policy(m)
            assert actual == expected and all(value is True for value in actual.values())
        assert checked_file(base) == BASE_SHA
        if create:
            os.link(candidate, target)
            os.link(candidate.with_suffix('.sha256'), digest)
    checked_file(target)
    print('Temporary Data launchd policy verified: 28 baseline entries plus ' + JOB)


if __name__ == '__main__':
    prepare()
