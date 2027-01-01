"""Carry the user's existing private settings forward, offline, without a device."""
import hashlib
import os
import runpy
import subprocess
import tempfile
from pathlib import Path

import hes_daily as daily
import hes_lzma
from hes_symbol_seed import OPTIONS

BASE = daily.ROOT / 'private/ufs-active.xfK3XM/unsigned/HES-xfK3XM-daily-menu-unsigned.img'
SHA = '9effb7d4137d6895e680dcc7d98f56b850353cd9b381ca532f775947ee722e04'

def main():
    if not __debug__ or not any(os.getenv(k)=='1' for k in ('HES_YK_DAILY','HES_ALB_DAILY')) or not all(os.getenv(k) == '1' for k in (
            'HES_WIFI_PERSONAL', 'HES_BT_PERSONAL', 'HES_REUSE_XFK3XM')):
        raise SystemExit('Requires an explicit private direct-boot build')
    os.umask(0o077)
    work = daily.work()
    assert work.stat().st_uid == os.getuid() and not work.stat().st_mode & 0o077
    assert not any(os.path.lexists(work / n) for n in ('personal.bin', 'controller.bin'))
    assert BASE.resolve() == BASE and not BASE.stat().st_mode & 0o077
    img = BASE.read_bytes()
    assert hashlib.sha256(img).hexdigest() == SHA
    disk = runpy.run_path(str(Path(__file__).with_name('prepare-od16.py')))
    bt = runpy.run_path(str(daily.ROOT / 'hes/daily/identity.py'))
    wifi = runpy.run_path(str(daily.ROOT / 'hes/daily/network.py'))
    with tempfile.TemporaryDirectory(dir=work) as directory:
        tmp = Path(directory)
        (tmp / 'packed').write_bytes(img[0x102000:])
        hes_lzma.decode(tmp / 'packed', tmp / 'data.fat')
        with (tmp / 'seed').open('xb') as f:
            subprocess.run(['mtype', '-i', tmp / 'data.fat',
                            '::EFI/UniXNU/Payloads/scratch-data.img'], stdout=f, check=True)
        disk['expand'](tmp / 'seed', tmp / 'seed.raw')
        nvm = daily.FW / 'bt/hmtnv20.b2e'
        with disk['mount'](tmp / 'seed.raw', OPTIONS + ['on', '-readonly']) as m:
            for rel in (daily.JOIN, nvm):
                p = m / rel
                st = p.lstat()
                assert p.resolve() == p and p.is_file() and st.st_nlink == 1
                assert (st.st_uid, st.st_gid, st.st_mode & 0o777) == (0, 0, daily.mode(rel))
        with disk['mount'](tmp / 'seed.raw', OPTIONS + ['off', '-readonly']) as m:
            profile = (m / daily.JOIN).read_bytes()
            local = (m / nvm).read_bytes()
        stock = (daily.STOCK / 'tree/vendor/bt_firmware/image/hmtnv20.b2e').read_bytes()
        offset = bt['address_offset'](stock)
        assert offset == bt['address_offset'](local)
        assert local[:offset] == stock[:offset] and local[offset+6:] == stock[offset+6:]
        address = local[offset:offset+6][::-1]
        assert bt['valid'](address) and wifi['valid'](profile)
        for filename, data in (('personal.bin', profile), ('controller.bin', address)):
            with (work / filename).open('xb') as f:
                f.write(data)
        assert daily.personal() == profile and bt['nvm'](work, stock) == local
    print('Existing private network and local Bluetooth settings verified without device access')

if __name__ == '__main__':
    main()
