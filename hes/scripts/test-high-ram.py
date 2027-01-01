"""Replay the packed HES 4K bootstrap and test the generated DarwinBoot memory policy."""
import argparse
import hashlib
import runpy
import struct
import subprocess
import tempfile
import tomllib
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn import arm64_const as arm
from hes_high_ram import FLOOR, LIMIT, BLOCK, STEP, OFFSET, WINDOW, ROOT, PLATFORM, check_geometry
from hes_persona_adt import parse
import hes_lzma


def bootstrap(kernel):
    signature = struct.pack('<III',0xd2800011+(0x40d<<5),0xf2a00011+(0xfd40<<5),0xf2e00011+(0x60<<5))
    assert kernel.count(signature)==1
    anchor=kernel.index(signature)-24
    pages=(struct.unpack_from('<I',kernel,anchor+8)[0]>>10)&0xfff
    assert pages==34
    code=kernel[anchor-0x15c:anchor+48]
    assert struct.unpack_from('<III',code)==(0xaa0003e4,0xaa1603ee,0xaa1703ef)
    pc,root=0x10000,0x200000
    page=4096
    last=root+(pages-1)*page
    va=0xfffffff007004000
    assert va%BLOCK==OFFSET
    for start,length,busy,valid in [
            (FLOOR+OFFSET,6<<30,False,True),
            (FLOOR+OFFSET,WINDOW,False,True),
            (FLOOR+BLOCK+OFFSET,WINDOW,False,True),
            (FLOOR+OFFSET,WINDOW,True,False),
            (FLOOR+OFFSET,16<<30,False,False)]:
        # Execute the linked pair of V=P and kernel-VA mapping loops, including
        # the actual page pool checks and separate framebuffer descriptor.
        cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
        cpu.mem_map(pc,page)
        cpu.mem_write(pc,code)
        cpu.mem_map(root,pages*page)
        if busy:
            cpu.mem_write(root+24,struct.pack('<Q',3))
        for reg,value in [(0,start),(22,va),(23,start),(24,length),(25,root)]:
            cpu.reg_write(getattr(arm,'UC_ARM64_REG_X'+str(reg)),value)
        cpu.emu_start(pc,pc+len(code),count=120000)
        final=cpu.reg_read(arm.UC_ARM64_REG_PC)
        used=cpu.reg_read(arm.UC_ARM64_REG_X2)
        tables=bytes(cpu.mem_read(root,pages*page))
        def read(addr):
            assert root<=addr<root+len(tables) and not addr%8
            return struct.unpack_from('<Q',tables,addr-root)[0]
        if not valid:
            assert final==pc+0x15c-8,hex(final)
            assert read(root+24)==(3 if busy else 0)
            assert read(last+490*8)!=0x600000fd40040d
            continue
        assert final==pc+len(code) and root+2*page<=used<last
        assert read(root+24)==last+3 and read(last+490*8)==0x600000fd40040d
        # The bootstrap covers whole 2 MiB blocks, independently of the later
        # 4 KiB allocator. Check every leaf and that the roots never alias.
        seen=set()
        for address,directory in ((start,root),(va,root+page)):
            mapped=set()
            for off in range(0,length,STEP):
                l1=read(directory+(((address+off)>>30)&255)*8)
                l2=l1&~4095
                assert l1==l2+3 and root+2*page<=l2<=used
                mapped.add(l2)
                leaf=read(l2+(((address+off)>>21)&511)*8)
                assert leaf==((start+off)&~(STEP-1))|0x40000000000601,(hex(off),hex(leaf))
            assert not seen.intersection(mapped)
            seen.update(mapped)
        assert len(seen)==(used-root)//page-1
        print(f'ARM64 packed bootstrap {start:#x} {length>>20} MiB, '
              f'{2*(length//STEP)} checked block descriptors, '
              f'{len(seen)+2} of {pages-1} non-framebuffer table pages used')
    print('Occupied framebuffer L1 entry and oversized 16 GiB bootstrap rejected')


def main(build):
    assert (build/'status').read_text().strip()=='verified'
    release=build/'release'
    image,=[p for p in release.glob('HES-E9-*-boot_a.img')]
    assert not image.is_symlink()
    boot=image.read_bytes()
    digest=hashlib.sha256(boot).hexdigest()
    assert f'{digest}  {image.name}' in (release/'SHA256SUMS').read_text().splitlines()
    adt=tomllib.loads((build/'d121-work/hes/board.toml').read_text())['payload']['adt']
    daily='owned_memory_outside_reserved' in adt
    validate_image(boot, daily, adt=adt, linked=build/'d121-work/kernel.macho')


def validate_image(boot, daily, *, adt=None, linked=None):
    """Exercise the entry in a released carrier, even after trimming the build."""
    if not __debug__:
        raise RuntimeError('requires assertions')
    digest=hashlib.sha256(boot).hexdigest()
    assert boot.startswith(b'ANDROID!') and len(boot)==4096+hes_lzma.image_bytes(daily)
    assert struct.unpack_from('<I',boot,8)[0]==struct.unpack_from('<Q',boot,4112)[0]==len(boot)-4096
    with tempfile.TemporaryDirectory() as d:
        tmp=Path(d)
        (tmp/'payload').write_bytes(boot[0x102000:])
        hes_lzma.decode(tmp/'payload',tmp/'fat')
        def get(name):
            return subprocess.check_output(['mtype','-i',tmp/'fat','::EFI/UniXNU/'+name])
        kernel=get('Payloads/kernel.macho')
        path=linked if linked is not None else tmp/'kernel.macho'
        if linked is None:
            path.write_bytes(kernel)
        else:
            assert path.read_bytes()==kernel
        assert b'MARK RAMWIN page=' in kernel
        check_geometry(path)
        chosen=parse(get('Payloads/kernel.macho.adt'))['chosen',]
        assert chosen['darwinboot-memory-floor']==struct.pack('<Q',FLOOR)
        assert chosen['darwinboot-memory-size']==struct.pack('<Q',WINDOW)
        assert chosen['darwinboot-memory-excluded']==bytes(64*16)
        assert chosen['darwinboot-loader-inputs']==bytes(64)
        if daily:
            if adt is not None:
                assert adt['owned_memory_outside_ranges']==64
                assert adt['owned_memory_outside_reserved']==['0xafd00000:0x70000','0xb0000000:0x8000000']
            assert chosen['darwinboot-memory-outside']==bytes(64*16)
            assert chosen['darwinboot-memory-outside-kept']==struct.pack('<4Q',0xafd00000,0x70000,0xb0000000,0x8000000)
        else:
            assert 'darwinboot-memory-outside' not in chosen
        assert FLOOR+OFFSET+WINDOW<=LIMIT
        manifest=get('unixnu.toml')
        assert b'window-auto=0' in manifest and b'maxmem=' not in manifest
        config=tomllib.loads(manifest.decode())
        entry,=[e for e in config['entry'] if e['id']==config['boot']['default']]
        assert entry['id']=='xnu' and entry['path']=='Payloads/kernel.macho'
        if daily:
            assert [token for token in entry['args'].split() if token.startswith('memory-outside=')]==['memory-outside=0']
        bootstrap(kernel)
        runpy.run_path(str(Path(__file__).with_name('test-kmem-budget.py')))['check'](
            path,entry['args'].split())
        subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Werror','-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all','-I',PLATFORM/'DarwinBoot',
                        ROOT/'hes/tests/high-ram.cpp','-o',tmp/'map'],check=True)
        subprocess.run([tmp/'map'],check=True)
        print(f'Packed 4 KiB high memory profile verified {digest}')


def check_compact_image(image):
    validate_image(Path(image).read_bytes(), True)


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('requires assertions')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    main(parser.parse_args().build.resolve())
