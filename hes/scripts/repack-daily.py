"""Repackage the verified 0S1IAQ payload locally. Never contacts a device.

Run with private/shim-test/bin/python -B hes/scripts/repack-daily.py.
The source is a private release. Its stored credential stays inside the
compressed filesystem. Never copy this build to a public release directory.
"""
import hashlib
import os
from pathlib import Path
import secrets
import string
import struct
import subprocess
import tempfile

import hes_lzma

SCRIPTS = Path(__file__).resolve().parent
ROOT = SCRIPTS.parents[1]
PRIVATE = ROOT/'private'
SOURCE = PRIVATE/'ufs-active.0S1IAQ'
IMAGE = 'HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img'
STOCK = 'HES-original-boot_a.img'
SOURCE_SHA = 'c88e62ce74a85a7e1b75c75c123cf025867b8d7eedda5d1e83575b82fc7f6c2e'
STOCK_SHA = '565f1e43e9f817e3bb07a5c7629ba286c021d658ed8cdb2535ddc464c01c98b2'
PAYLOAD = 0x102000


def digest(data):
    return hashlib.sha256(data).hexdigest()


def compact(old, shim):
    assert len(old)==PAYLOAD+hes_lzma.DAILY_RESERVED
    assert old[:8]==b'ANDROID!' and old[4152:4156]==b'ARMd'
    assert struct.unpack_from('<4I',old,8)==(len(old)-4096,0,0,1584)
    assert struct.unpack_from('<Q',old,4112)[0]==len(old)-4096
    assert struct.unpack_from('<I',old,40)[0]==4 and old[1580:1584]==bytes(4)
    assert struct.unpack_from('<8sQII',old,PAYLOAD)==(b'HESLZMA1',224<<20,4<<20,56)
    end = PAYLOAD+hes_lzma.DAILY_STORED
    cursor = 24+8*56
    for i in range(56):
        pos,n = struct.unpack_from('<II',old,PAYLOAD+24+8*i)
        assert pos==cursor and n>13 and PAYLOAD+pos+n<=end
        cursor = (pos+n+7)&~7
    if any(memoryview(old)[PAYLOAD+cursor:]):
        raise ValueError('source contains nonzero bytes after the last stream')
    assert len(shim)==4096 and shim[:16]==old[4096:4112] and shim[24:64]==old[4120:4160]
    size = hes_lzma.image_bytes(True)
    assert size==end-4096==struct.unpack_from('<Q',shim,16)[0]
    # Only the Android v4 kernel length and the ARM64 shim may change.
    new = bytearray(old[:end])
    struct.pack_into('<I',new,8,size)
    new[4096:8192]=shim
    assert new[:8]==old[:8] and new[12:4096]==old[12:4096]
    assert new[8192:]+bytes(len(old)-end)==old[8192:]
    return bytes(new)


def main():
    if not __debug__:
        raise RuntimeError('assertions required')
    os.umask(0o077)
    os.chdir(ROOT)
    assert not (PRIVATE/'.ufs-diag-lock').exists()
    assert (SOURCE/'status').read_text().strip()=='verified'
    src=SOURCE/'release'
    old=(src/IMAGE).read_bytes()
    assert digest(old)==SOURCE_SHA and digest((src/STOCK).read_bytes())==STOCK_SHA
    assert 'Read back boot image' in (SOURCE/'linked.txt').read_text()
    py=PRIVATE/'shim-test/bin/python'
    env=dict(os.environ,HES_REV='121',HES_DAILY='1',HES_QUIET_BOOT='1',PYTHONDONTWRITEBYTECODE='1')
    env.pop('PYTHONOPTIMIZE',None)
    env.pop('CCC_OVERRIDE_OPTIONS',None)
    with tempfile.TemporaryDirectory(dir=PRIVATE,prefix='.compact-') as d:
        tmp=Path(d)
        stage=tmp/'out'
        release=stage/'release'
        release.mkdir(parents=True,mode=0o700)
        subprocess.run(['clang','--target=aarch64-none-elf','-DHES_DAILY=1','-DHES_QUIET_BOOT=1',
                        '-c',SCRIPTS/'hes-shim.S','-o',tmp/'shim.o'],check=True,env=env)
        subprocess.run(['ld.lld','--image-base=0','-Ttext=0','--oformat=binary',
                        tmp/'shim.o','-o',tmp/'shim.bin'],check=True,env=env)
        boot=compact(old,(tmp/'shim.bin').read_bytes())
        image=release/IMAGE
        image.write_bytes(boot)
        assert image.read_bytes()==boot
        del old
        # Exercise the same release file at multiple physical entry addresses.
        scratch=tmp/'private/hes-d121'
        scratch.mkdir(parents=True)
        os.link(image,scratch/'hes-w00-d121-debug-v4.img')
        def run(args,cwd=ROOT):
            return subprocess.check_output(args,text=True,cwd=cwd,env=env)
        report=run([py,'-B',SCRIPTS/'test-shim-d88.py'],tmp)
        assert report.count('FD, FAT, entry OK')==2 and 'overlap guard OK' in report
        report+=run([py,'-B','-c',
                     'import sys,runpy;sys.path.insert(0,sys.argv[1]);'
                     'runpy.run_path(sys.argv[2])["check_compact_image"](sys.argv[3])',
                     SCRIPTS,SCRIPTS/'test-high-ram.py',image])
        assert 'Packed 4 KiB high memory profile verified '+digest(boot) in report
        # The translator, drivers and OS data are bit-identical to the parent.
        # Re-run the linked checks using the kernel extracted from this release.
        packed=tmp/'store'
        packed.write_bytes(boot[PAYLOAD:])
        hes_lzma.decode(packed,tmp/'fat')
        kernel=tmp/'kernel.macho'
        with kernel.open('xb') as out:
            subprocess.run(['mtype','-i',tmp/'fat','::EFI/UniXNU/Payloads/kernel.macho'],
                           stdout=out,check=True)
        # Same 26C5035r framebuffer ABI. The trimmed parent release retains
        # the entry name, while 3ydom0 retains the generated header.
        header=PRIVATE/'ufs-active.3ydom0/d121-work/display/OriginalLegacyFramebufferABI.h'
        assert digest(header.read_bytes())=='cf248916cea4f531ae5c91baa7d54e45b4bb230b026144eb2b29f097ed3103c8'
        assert 'opaque423_109663' in (SOURCE/'linked.txt').read_text()
        (tmp/'display').mkdir()
        (tmp/'display'/header.name).write_bytes(header.read_bytes())
        linked=''
        for check in ('gmu-async','scanout','refresh','fast-present','intf','frame-sync','hid-ids'):
            linked+=run([py,'-B',SCRIPTS/('test-'+check+'-linked.py'),kernel])
        assert 'ARM64 touchSend: 2048' in linked
        (stage/'linked.txt').write_text(linked)
        subprocess.run(['/bin/cp','-c','-n',src/STOCK,release/STOCK],check=True)
        assert all(not (release/n).stat().st_mode&0o077 for n in (IMAGE,STOCK))
        (release/'SHA256SUMS').write_text(f'{digest(boot)}  {IMAGE}\n{STOCK_SHA}  {STOCK}\n')
        report+=run(['shasum','-a','256','-c','SHA256SUMS'],release)
        (release/'preflight.txt').write_text(
            f'Compact carrier, source 0S1IAQ {SOURCE_SHA}\n'
            f'Android boot v4, {len(boot)} bytes, {digest(boot)}\n'
            '56 streams decoded. Original FD and complete store including reconstructed zero tail identical.\n'
            'Kernel, ADT, temporary Data, personal profile and firmware inherited unchanged.\n'
            'Refer to 0S1IAQ for the original guest APFS readback and driver simulation reports.\n'+report)
        (stage/'status').write_text('verified\n')
        suffix=''.join(secrets.choice(string.ascii_letters+string.digits) for _ in range(6))
        dest=PRIVATE/('ufs-active.'+suffix)
        assert not os.path.lexists(dest)
        stage.rename(dest)
        print(dest, len(boot), digest(boot))


if __name__=='__main__':
    main()
