"""Build a standard AVB-signed HES development boot image, entirely offline.

Only a project development key signs our own boot image. No changes to the
tablet, OEM trust settings, rollback counters or other partitions. Verifying
this release locally cannot establish that a device trusts its signing key.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import secrets
import shutil
import stat
import string
import struct
import subprocess
import sys
import tempfile

import hes_lzma

ROOT = Path(__file__).resolve().parents[2]
PRIVATE = ROOT/'private'
TOOL = PRIVATE/'bin/hes-avbtool.py'
# AOSP external/avb refs/tags/android-16.0.0_r1, avbtool.py
TOOL_SHA = 'e5a664a38db623da00f080219bc0ee60a640a9dc4a872803616fae4938ac749b'
KEYDIR = PRIVATE/'hes-signing'
KEY = KEYDIR/'development.pem'
PUB = KEYDIR/'development.pub.pem'
NAME = 'HES-E9-4K-OD-SMP-HWSCHED-Render-boot_a.img'
STOCK = 'HES-original-boot_a.img'
STOCK_SHA = '565f1e43e9f817e3bb07a5c7629ba286c021d658ed8cdb2535ddc464c01c98b2'
# Keep entry-probe builds pinned to 3ydom0. Each control is identified by
# both the original release directory and the digest of its entire payload.
CONTROL_SHA = 'bde3a45159f8c73374ebb787feb756fb44e5bafb2e3c9181ed19b1b82d4a1c73'
PREVIOUS_SHA = '65c8c298dff36bc54e0c69488f1fdf25f4f4212335d15a9aa2c7ee863c8a2e48'
STORAGE_SHA = 'b89235e905c03c9e4bfa5094fdcf45a6035354085089ce73ffa223a5f310b906'
LEGACY = {
    CONTROL_SHA: 'ufs-active.3ydom0',
    PREVIOUS_SHA: 'ufs-active.Dk0upx',
    STORAGE_SHA: 'ufs-active.YkNyaZ',
}
PROBE_SHA = '9ca70061843481fa826cdbaeabe7c0b953989b116329e5e7d39c144d855a0f8b'
# The board firmware target is common to boot, init_boot and vendor_boot.
# Do not copy an Android fingerprint or claim an Android OS / patch level
# for the custom payload. The project key and image identity stay distinct.
PROBE_PROPS = (
    ('com.oem.base_version', 'HES-LGRP11-CHN 11.0.0.117'),
    ('org.unixnu.boot.profile', 'hes-w00-3ydom0-entry-probe'),
)
PARTITION = 96 << 20
ALGORITHM = 'SHA256_RSA4096'


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()


def run(*args, cwd=None):
    return subprocess.check_output(args, text=True, cwd=cwd, stdin=subprocess.DEVNULL)


def avb(*args, cwd=None):
    if TOOL.is_symlink() or not TOOL.is_file() or sha(TOOL)!=TOOL_SHA:
        raise RuntimeError('Missing or unexpected AOSP android-16.0.0_r1 avbtool.py')
    return run(sys.executable, '-B', TOOL, *args, cwd=cwd)


def check_private(path):
    s=path.lstat()
    if (not stat.S_ISREG(s.st_mode) or s.st_uid!=os.getuid() or
            s.st_mode&0o077 or s.st_nlink!=1 or path.resolve()!=path):
        raise RuntimeError('Expected a private, local regular file')


def signing_key(create):
    if create:
        KEYDIR.mkdir(mode=0o700, exist_ok=True)
    s=KEYDIR.lstat()
    assert stat.S_ISDIR(s.st_mode) and s.st_uid==os.getuid() and not s.st_mode&0o077
    assert KEYDIR.resolve()==KEYDIR
    if create and not os.path.lexists(KEY) and not os.path.lexists(PUB):
        with tempfile.TemporaryDirectory(dir=KEYDIR) as d:
            p=Path(d)/'development.pem'
            run('openssl','genpkey','-quiet','-algorithm','RSA','-pkeyopt','rsa_keygen_bits:4096','-out',p)
            run('openssl','pkey','-in',p,'-check','-noout')
            public=run('openssl','pkey','-in',p,'-pubout')
            # Atomic creation, never overwrite a pre-existing key.
            os.link(p,KEY)
            with PUB.open('x') as out:
                out.write(public)
    check_private(KEY)
    check_private(PUB)
    assert PUB.read_text()==run('openssl','pkey','-in',KEY,'-pubout')
    return KEY


def properties(info):
    lines = [s.strip() for s in info.splitlines() if s.strip().startswith('Prop:')]
    return [re.fullmatch(r"Prop: ([a-zA-Z0-9_.]+) -> '([^']*)'", line).groups()
            for line in lines]


def prepare_probe(image, stock, tmp):
    """Replace just the control's entry page and replay the resulting image."""
    assert sha(image)==CONTROL_SHA and sha(stock)==STOCK_SHA
    assert properties(avb('info_image','--image',stock)).count(PROBE_PROPS[0])==1
    scripts=ROOT/'hes/scripts'
    py=PRIVATE/'shim-test/bin/python'
    obj,shim=tmp/'shim.o',tmp/'shim.bin'
    run('clang','--target=aarch64-none-elf','-DHES_QUIET_BOOT=1','-DHES_ENTRY_PROBE=1',
        '-c',scripts/'hes-shim.S','-o',obj)
    run('ld.lld','--image-base=0','-Ttext=0','--oformat=binary',obj,'-o',shim)
    page=shim.read_bytes()
    with image.open('r+b') as out:
        out.seek(4096)
        assert len(page)==4096 and out.read(64)==page[:64]
        out.seek(4096)
        out.write(page)
    assert sha(image)==PROBE_SHA
    test_image=tmp/'private/hes-d121/hes-w00-d121-debug-v4.img'
    test_image.parent.mkdir(parents=True)
    test_image.symlink_to(image.resolve())
    env=dict(os.environ,HES_REV='121',HES_DAILY='0',HES_QUIET_BOOT='1',HES_ENTRY_PROBE='1')
    proof=subprocess.check_output([py,'-B',scripts/'test-shim-d88.py'],text=True,cwd=tmp,env=env)
    assert proof.count('entry probe: green before copy')==2 and 'overlap guard OK' in proof
    proof+=run(py,'-B','-c','import runpy,sys,pathlib;sys.path.insert(0,sys.argv[1]);'
               'runpy.run_path(sys.argv[1]+"/test-high-ram.py")["validate_image"]('
               'pathlib.Path(sys.argv[2]).read_bytes(),False)',scripts,image)
    assert 'Packed 4 KiB high memory profile verified '+PROBE_SHA in proof
    test_image.unlink()
    return proof


def verify(path, expected):
    """Verify the actual footer, RSA signature and hash of the boot contents."""
    check_private(path)
    assert path.stat().st_size==PARTITION
    with path.open('rb') as f:
        header=f.read(4160)
        assert header[:8]==b'ANDROID!' and header[4152:4156]==b'ARMd'
        assert struct.unpack_from('<I',header,40)==(4,)
        size=struct.unpack_from('<I',header,8)[0]
        daily = expected not in LEGACY and expected != PROBE_SHA
        assert size==hes_lzma.image_bytes(daily)==struct.unpack_from('<Q',header,4112)[0]
        f.seek(-64,2)
        magic,major,minor,n,offset,length=struct.unpack('>4sIIQQQ28x',f.read())
        assert (magic,major,minor)==(b'AVBf',1,0)
        assert n==size+4096 and n<=offset and 0<length<=PARTITION-4096-offset
        f.seek(offset)
        assert f.read(4)==b'AVB0'
        f.seek(0)
        original=hashlib.sha256(f.read(n)).hexdigest()
        assert original==expected
    # avbtool resolves the "boot" descriptor as <dir>/boot.img.
    with tempfile.TemporaryDirectory(dir=PRIVATE) as d:
        link=Path(d)/'boot.img'
        link.symlink_to(path.resolve())
        info=avb('info_image','--image','boot.img',cwd=d)
        assert re.findall(r'^Algorithm:\s+(\S+)',info,re.M)==[ALGORITHM]
        assert re.findall(r'^\s*Flags:\s+(\S+)',info,re.M)==['0','0']
        assert re.findall(r'^\s*Partition Name:\s+(\S+)',info,re.M)==['boot']
        assert re.findall(r'^\s*Hash Algorithm:\s+(\S+)',info,re.M)==['sha256']
        assert re.findall(r'^Rollback Index:\s+(\d+)',info,re.M)==['0']
        assert properties(info)==(list(PROBE_PROPS) if expected==PROBE_SHA else [])
        verification=avb('verify_image','--image','boot.img','--key',PUB,cwd=d)
        assert 'Successfully verified footer and '+ALGORITHM in verification
        assert f'Successfully verified sha256 hash of boot.img for image of {n} bytes' in verification
    return (f'AOSP avbtool verified boot hash and {ALGORITHM} signature using the local development public key.\n'
            f'Boot partition {PARTITION} bytes. Original {n} bytes, SHA-256 {original}.\n'
            f'AVB 1.0 footer, VBMeta offset {offset}, size {length}. Header and descriptor flags 0.\n'
            f'Development public PEM SHA-256 {sha(PUB)}. Device trust untested.\n')


def verify_release(source, readback_sha256=None):
    """Accept only a complete partition. An old preflight checks just the payload."""
    if not __debug__:
        raise RuntimeError('requires assertions')
    release=source/'release'
    image=release/NAME
    check_private(image)
    size=image.stat().st_size
    if size != PARTITION:
        raise ValueError(f'boot_a requires {PARTITION} bytes, found {size}. '
                         'A short image can leave earlier AVB data in the partition. '
                         'This file is a build input only.')
    assert (source/'status').read_text().strip()=='verified'
    check_private(PUB)
    check_private(release/STOCK)
    report=(release/'preflight.txt').read_text()
    digest,=re.findall(r'^Signed release SHA-256 ([0-9a-f]{64})$',report,re.M)
    raw,=re.findall(r'^Boot partition \d+ bytes\. Original \d+ bytes, SHA-256 ([0-9a-f]{64})\.$',report,re.M)
    assert set((release/'SHA256SUMS').read_text().splitlines())=={
        digest+'  '+NAME, STOCK_SHA+'  '+STOCK}
    assert sha(image)==digest and sha(release/STOCK)==STOCK_SHA
    assert 'Packed 4 KiB high memory profile verified '+raw in report
    summary=verify(image,raw)
    assert report.startswith(summary)
    summary+=f'Full boot_a SHA-256 {digest}\n'
    if readback_sha256 is not None:
        if not re.fullmatch(r'[0-9a-fA-F]{64}',readback_sha256):
            raise ValueError('Expected exactly one SHA-256 of all 96 MiB of boot_a')
        if readback_sha256.lower()!=digest:
            raise ValueError('Full boot_a readback mismatch. Stop before reboot.')
        summary+='Supplied whole-partition digest matches the complete release.\n'
    else:
        summary+='Local file only. Device boot_a readback has not been checked.\n'
    return summary


def build(source, create, fresh=False, probe=False):
    assert source.parent==PRIVATE and re.fullmatch(r'ufs-active\.[a-zA-Z0-9]{6}',source.name)
    assert (source/'status').read_text().strip()=='verified'
    release=source/'release'
    image,stock=release/NAME,release/STOCK
    check_private(image)
    check_private(stock)
    digest=sha(image)
    control=digest in LEGACY
    if probe:
        assert digest==CONTROL_SHA and not create and not fresh
    if control:
        assert not fresh and source.name==LEGACY[digest]
    assert image.stat().st_size==hes_lzma.image_bytes(not control)+4096
    assert sha(stock)==STOCK_SHA
    assert set((release/'SHA256SUMS').read_text().splitlines())=={
        digest+'  '+NAME, STOCK_SHA+'  '+STOCK}
    report=(release/'preflight.txt').read_text()
    assert 'Packed 4 KiB high memory profile verified '+digest in report
    assert 'overlap guard OK' in report and 'ARM64' in (source/'linked.txt').read_text()
    if fresh:
        # Only the daily build runner may finish its own unpublished raw file.
        work=Path(os.environ['HES_DAILY_WORK']).resolve(strict=True)
        assert str(source) in (work/'daily-build.out').read_text().splitlines()
        assert 'Read back boot image' in (work/'readback.log').read_text()
    if fresh:
        (source/'status').write_text('awaiting AVB\n')
    limit=int(avb('add_hash_footer','--partition_name','boot','--partition_size',
                  str(PARTITION),'--calc_max_image_size'))
    assert image.stat().st_size<=limit
    key=signing_key(create)
    with tempfile.TemporaryDirectory(dir=PRIVATE,prefix='.hes-sign-') as d:
        stage=Path(d)/'staged'
        out=stage/'release'
        out.mkdir(parents=True,mode=0o700)
        signed=out/NAME
        # Separate inode, with copy-on-write on the same APFS volume.
        if sys.platform=='darwin':
            run('/bin/cp','-c','-n',image,signed)
        else:
            shutil.copyfile(image,signed)
        assert sha(signed)==digest
        props=[]
        if probe:
            proof=prepare_probe(signed,stock,Path(d))
            digest=PROBE_SHA
            props=[arg for k,v in PROBE_PROPS for arg in ('--prop',k+':'+v)]
            report=('Probe only. Board target '+PROBE_PROPS[0][1]+'. No Android security patch claim.\n'
                    'Only the entry page differs before signing. No daily drivers or network profile.\n'
                    +proof+'\nUnmodified control reference:\n'+report)
        avb('add_hash_footer','--image',signed,'--partition_name','boot',
            '--partition_size',str(PARTITION),'--hash_algorithm','sha256',
            '--algorithm',ALGORITHM,'--key',key,*props)
        summary=verify(signed,digest)
        final=sha(signed)
        (out/'preflight.txt').write_text(summary+f'Signed release SHA-256 {final}\n\n'
            f'Original payload tests for {source.name}\n'+report)
        (out/'SHA256SUMS').write_text(f'{final}  {NAME}\n{STOCK_SHA}  {STOCK}\n')
        if fresh:
            (source/'status').write_text('finalizing\n')
            for name in (NAME,'preflight.txt','SHA256SUMS'):
                (out/name).replace(release/name)
            run('shasum','-a','256','-c','SHA256SUMS',cwd=release)
            (source/'status').write_text('verified\n')
            dest=source
        else:
            run('/bin/cp','-c','-n',stock,out/STOCK)
            run('shasum','-a','256','-c','SHA256SUMS',cwd=out)
            shutil.copyfile(source/'linked.txt',stage/'linked.txt')
            (stage/'status').write_text('verified\n')
            suffix=''.join(secrets.choice(string.ascii_letters+string.digits) for _ in range(6))
            dest=PRIVATE/('ufs-active.'+suffix)
            assert not os.path.lexists(dest)
            stage.rename(dest)
    print(summary+f'{dest} {final}')


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    os.umask(0o077)
    os.environ['PATH']='/opt/homebrew/opt/openssl@3/bin:'+os.environ['PATH']
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate',type=Path)
    parser.add_argument('--create-key',action='store_true')
    parser.add_argument('--readback-sha256',help='compare an independently read full boot_a digest (with --verify only)')
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument('--verify',action='store_true')
    mode.add_argument('--finish-build',action='store_true')
    mode.add_argument('--entry-probe',action='store_true',help='offline diagnostic from 3ydom0 only')
    args=parser.parse_args()
    if args.readback_sha256 is not None and not args.verify:
        parser.error('--readback-sha256 requires --verify')
    if args.verify and args.create_key:
        parser.error('--verify does not create a key')
    source=args.candidate.resolve(strict=True)
    if args.verify:
        try:
            print(verify_release(source,args.readback_sha256))
        except (AssertionError, OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as exc:
            raise SystemExit(f'boot_a verification failed: {str(exc) or "invalid manifest or partition"}') from None
    else:
        build(source,args.create_key,args.finish_build,args.entry_probe)
