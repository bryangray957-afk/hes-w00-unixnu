"""Check both variants offline. Optionally compare the .03 cache or two releases."""
import argparse
from pathlib import Path
import struct
import tempfile

import hes_iceland_display as display


def rejects(fn, *args):
    try:
        fn(*args)
    except ValueError:
        return
    raise AssertionError('accepted incompatible display settings')


parser = argparse.ArgumentParser()
parser.add_argument('--cache', type=Path)
parser.add_argument('--images', type=Path, nargs=2, metavar=('ICELAND', 'CONTROL'))
options = parser.parse_args()
cache = options.cache
assert not display.requested({}) and not display.requested({'HES_ICELAND_DISPLAY': '0'})
assert display.requested({'HES_CA_BGRA': '1'}) and display.requested({'HES_ICELAND_DISPLAY': '1'})
rejects(display.requested, {'HES_CA_BGRA': '0', 'HES_ICELAND_DISPLAY': '1'})
rejects(display.requested, {'HES_ICELAND_DISPLAY': 'yes'})
pair = display.settings('macos-27.3-26C5035r')
log = display.BOARD.parent/'evidence/full-6subsys-v15-boot.log'
args, = (line.split('boot-args = ', 1)[1].split() for line in log.read_text(errors='replace').splitlines()
         if 'boot-args = ' in line and 'iceland-gpu=11' in line)
display.check_args(args)
for expected in display.COMMON + display.HANDOFF:
    rejects(display.check_args, [s for s in args if s != expected])
    rejects(display.check_args, args + [expected])
assert all('iceland-' not in flag and 'opd2513-' not in flag for flag in display.COMMON + display.HANDOFF)
rejects(display.settings, 'macos-27.3')
with tempfile.TemporaryDirectory() as tmp:
    alternate = Path(tmp)/'board.toml'
    alternate.write_text(display.BOARD.read_text().replace(pair[1], pair[0]))
    rejects(display.settings, display.PROFILE, alternate)


def prop(key, value):
    return struct.pack('<32sI', key, len(value)) + value + bytes(-len(value) % 4)


def tree(values=None, node=b'chosen', copies=1):
    root = struct.pack('<II', 1, 1) + prop(b'name', b'device-tree\0')
    props = [prop(b'name', node+b'\0')]
    if values is not None:
        props += [prop(b'text-fixups', b''.join(v.encode()+b'\0' for v in values))]*copies
    return root + struct.pack('<II', len(props), 0) + b''.join(props)


display.check_adt(tree(), False)
display.check_adt(tree(pair), True)
rejects(display.check_adt, tree(pair), False)
for wrong in (tree(), tree(pair[:1]), tree(pair[1:]), tree(pair[::-1]), tree(pair)[:-1],
              tree(pair, b'defaults'), tree(pair, copies=2)):
    rejects(display.check_adt, wrong, True)
if cache:
    with cache.open('rb') as f:
        for value in pair:
            name, offset, original, replacement = value.split(',')
            assert name == cache.name and original != replacement
            f.seek(int(offset, 16))
            assert f.read(4).hex() == original, offset
    print('Both QuartzCore instructions match the local 26C5035r subcache')


def payload(image, paired):
    import hashlib, subprocess, tomllib
    import hes_lzma
    from hes_persona_adt import parse
    if image.is_dir():
        image, = (image/'release').glob('*Render-boot_a.img')
    with tempfile.TemporaryDirectory() as tmp:
        packed, fat = Path(tmp)/'packed', Path(tmp)/'fat'
        with image.open('rb') as src:
            assert src.read(8)==b'ANDROID!' and image.stat().st_size==0x2702000
            src.seek(0x102000)
            packed.write_bytes(src.read())
        hes_lzma.decode(packed, fat)
        def get(name):
            return subprocess.check_output(['mtype', '-i', fat, '::EFI/UniXNU/'+name])
        cfg = tomllib.loads(get('unixnu.toml').decode())
        entry, = (e for e in cfg['entry'] if e['id']==cfg['boot']['default'])
        assert entry['type']=='xnu' and entry['path']=='Payloads/kernel.macho'
        assert entry['initrd']=='Payloads/scratch-data.img'
        flags = entry.pop('args').split()
        if paired:
            display.check_args(flags)
            flags = [f for f in flags if f not in display.HANDOFF]
        else:
            assert flags.count('gpu-bundle-system=0')==1
            flags.remove('gpu-bundle-system=0')
        adt = get(entry['path']+'.adt')
        display.check_adt(adt, paired)
        tree = parse(adt)
        chosen = tree[('chosen',)]
        assert len(chosen.pop('random-seed'))==256
        if paired:
            chosen.pop('text-fixups')
        names = [entry['path']+suffix for suffix in ('', '.gpuaddon', '.trustcache')]
        hashes = {name: hashlib.sha256(get(name)).digest() for name in names+[entry['initrd']]}
        return cfg, flags, tree, hashes


if options.images:
    experiment, control = options.images
    assert payload(experiment, True)==payload(control, False), 'unexpected non-display payload differences'
    print('Same kernel, GPU addon, trust cache, RAM Data and remaining boot options and ADT')
print('Iceland BGRA + layer ROI and stock control configuration OK')
