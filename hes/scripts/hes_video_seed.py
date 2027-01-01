# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build a video-enabled HES Data seed from the pinned M6 seed plus the HES
stock Iris VPU firmware (/private/var/firmware/vpu40_2v.mbn).

Only the file addition differs from M6; every existing APFS object and the
16 GiB sparse Data layout stay identical.  Offline only, no device I/O.
"""
import hashlib
import os
import runpy
import subprocess as sp
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
M6 = ROOT / 'private/ufs-active.M6sKO1/external/hes-data.bin'
M6_SUM = '748b039316d268dfb1a8b31d66445881c5bfbdfe4f86a4363cec44580a14f961'
M6_DBR_BYTES = 62715104
M6_BIN_BYTES = 62717952
STOCK = ROOT / 'private/hes-android/stock-117'
FW_REL = Path('private/var/firmware/vpu40_2v.mbn')


def firmware():
    sums = {n: h for h, n in (s.split('  ', 1) for s in (STOCK / 'firmware.sha256').read_text().splitlines())}
    rel = 'vendor/firmware/vpu40_2v.mbn'
    data = (STOCK / 'tree' / rel).read_bytes()
    if hashlib.sha256(data).hexdigest() != sums[rel]:
        raise ValueError('HES VPU firmware digest drift')
    if len(data) != 2490344:
        raise ValueError('unexpected HES VPU firmware size')
    return data


def reuse_m6_video(target, work):
    """Create <work>/data-hes-daily.dbr = M6 APFS data + vpu40_2v.mbn."""
    target = Path(target).resolve().parent / Path(target).name
    work = Path(work).resolve(strict=True)
    marker = target.with_suffix('.video')
    digest_file = target.with_suffix('.sha256')
    if marker.exists() or digest_file.exists() or target.exists():
        raise ValueError('declining to overwrite existing video seed ' + str(target))
    if M6.is_symlink() or not M6.is_file() or M6.stat().st_mode & 0o077:
        raise ValueError('private M6 seed required')
    raw_m6 = M6.read_bytes()
    if len(raw_m6) != M6_BIN_BYTES or hashlib.sha256(raw_m6).hexdigest() != M6_SUM:
        raise ValueError('M6 deployed seed digest mismatch')
    base = raw_m6[:M6_DBR_BYTES]
    if any(raw_m6[M6_DBR_BYTES:]):
        raise ValueError('M6 padding')
    fw = firmware()
    h = runpy.run_path(str(ROOT / 'hes/scripts/prepare-od16.py'))
    opts = ['-imagekey', 'diskimage-class=CRawDiskImage', '-owners']
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        tmp = Path(tmp)
        base_dbr = tmp / 'm6.dbr'
        base_dbr.write_bytes(base)
        raw = tmp / 'video.raw'
        h['expand'](base_dbr, raw)
        ids = {}
        with h['mount'](raw, opts + ['off']) as m:
            dest = m / FW_REL
            assert dest.parent.is_dir() and dest.parent.resolve() == dest.parent, 'missing firmware directory'
            assert not dest.exists()
            with dest.open('xb') as stream:
                stream.write(fw)
            dest.chmod(0o644)
            st = dest.stat()
            ids[st.st_ino] = (dest.name, dest.parent.stat().st_ino, st.st_mode)
        h['owners'](raw, ids)
        candidate = tmp / 'video.dbr'
        h['d'].pack(raw, candidate)
        check = tmp / 'verify.raw'
        h['expand'](candidate, check)
        with h['mount'](check, opts + ['on', '-readonly']) as m:
            p = m / FW_REL
            assert p.is_file() and p.read_bytes() == fw
            st = p.stat()
            assert (st.st_uid, st.st_gid, st.st_mode & 0o777) == (0, 0, 0o644)
        data = candidate.read_bytes()
        if len(data) > (128 << 20):
            raise ValueError('video Data seed exceeds the external descriptor limit')
    with target.open('xb') as f:
        f.write(data)
    digest = hashlib.sha256(data).hexdigest()
    digest_file.write_text(digest + '\n')
    marker.write_text('m6=' + M6_SUM + '\nfw=' + hashlib.sha256(fw).hexdigest() + '\n')
    print('Video Data seed: M6 + vpu40_2v.mbn ->', len(data), 'bytes, sha256', digest)
    return data
