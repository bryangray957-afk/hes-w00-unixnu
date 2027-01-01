"""Exercise the real profile merge and the encoded product properties."""
from pathlib import Path
import sys
import tomllib
from hes_screen import (KEY, CORNERS, OUTLINE, MENU_EDGES, MENU_HEIGHT, check, unoccluded,
                        DEFAULT_COLORS, SRGB_COLORS, product_colors, BALDUR_BGRA)

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'upstream/scripts'))
from unixnu.profiles import merge
from unixnu.devicetree import typed_properties

if not __debug__:
    raise SystemExit('requires assertions')
manifest = (root/'hes/board.toml').read_text()
profile = tomllib.loads((root/'upstream/profiles/os/macos-27.3-26C5035r/profile.toml').read_text())
base = merge(profile, tomllib.loads(manifest))
variant = merge(profile, tomllib.loads(unoccluded(manifest)))
assert base['adt']['product']['u32'][KEY] == profile['adt']['product']['u32'][KEY] == 1
assert variant['adt']['product']['u32'][KEY] == 0
product = dict(typed_properties(variant['adt']['product']))
nodes = {(): dict(typed_properties(variant['adt']['root'])), ('product',): product}
check(nodes)
base['adt']['product']['u32'][KEY] = 0
assert base == variant
for key, data in ((KEY, b'\0'), (KEY, b'\1\0\0\0'), (CORNERS, bytes(4)),
                  ('artwork-device-subtype', bytes(4)),
                  ('artwork-scale-factor', bytes(4))):
    try:
        check({**nodes, ('product',): {**product, key: data}})
    except ValueError:
        continue
    raise AssertionError(key)
for text in (unoccluded(manifest), manifest.replace('name = "hes"', 'name = "other"'),
             manifest.replace('26C5035r', 'unsupported')):
    try:
        unoccluded(text)
    except ValueError:
        continue
    raise AssertionError('incompatible manifest accepted')
print('HES product override only, preserved corners and scale, packed field checks OK')

trimmed = merge(profile, tomllib.loads(unoccluded(manifest, outline=True)))
assert tuple(trimmed['payload'].pop('text_fixups')) == OUTLINE and trimmed == variant
raw = b''.join(v.encode()+b'\0' for v in OUTLINE)
packed = {**nodes, ('chosen',): {'text-fixups': raw}}
check(packed, outline=True)
for bad in (nodes, {**packed, ('product',): {**product, 'text-fixups': raw}},
            {**nodes, ('chosen',): {'text-fixups': raw[:-1]}},
            {**nodes, ('chosen',): {'text-fixups': raw + raw}}):
    try:
        check(bad, outline=True)
    except ValueError:
        continue
    raise AssertionError('Invalid outline accepted')
try:
    unoccluded(manifest.replace('[payload]\n', '[payload]\ntext_fixups=[]\n'), outline=True)
except ValueError:
    pass
else:
    raise AssertionError('Combined display experiments accepted')
print('CoreUI outline only, no geometry/format overrides or missing/extra entries OK')

edged = merge(profile, tomllib.loads(unoccluded(manifest, outline=True, menu_edges=True)))
assert tuple(edged['payload'].pop('text_fixups')) == OUTLINE + MENU_EDGES + MENU_HEIGHT and edged == variant
assert len(MENU_EDGES)==len(set(row.split(',')[1] for row in MENU_EDGES))==7
for row in MENU_EDGES:
    name, offset, old, new = row.split(',')
    a,b=(int.from_bytes(bytes.fromhex(value),'little') for value in (old,new))
    assert a & 0xffe01fe0 == 0x1e601000 and ((a >> 13) & 255) in (0x34,0xb4)
    assert b == a + (11 << 13)  # same FMOV F64 register and sign, 20 -> 31
both = raw + b''.join(v.encode()+b'\0' for v in MENU_EDGES + MENU_HEIGHT)
check({**nodes, ('chosen',):{'text-fixups':both}}, outline=True, menu_edges=True)
for payload in (raw, both.rsplit(b"dyld_shared_cache_arm64e.01",1)[0], both[:-1], both+raw, both.replace(b'00f0671e',b'0090661e')):
    try:
        check({**nodes, ('chosen',):{'text-fixups':payload}},outline=True,menu_edges=True)
    except ValueError:
        continue
    raise AssertionError('Invalid menu margins accepted')
print('HES matching MenuBarAgent and AppKit 31 pt margins OK')

standard={**nodes, ('chosen',):{'text-fixups':both}}
assert not product_colors(standard)
reduced=merge(profile,tomllib.loads(unoccluded(manifest,outline=True,menu_edges=True,srgb=True)))
strings=reduced['adt']['product']['string']
assert all(strings[k]==v for k,v in SRGB_COLORS.items())
srgb_product=dict(typed_properties(reduced['adt']['product']))
srgb_tree={**standard,('product',):srgb_product}
assert product_colors(srgb_tree)
check(srgb_tree,outline=True,menu_edges=True,srgb=True)
strings.update(DEFAULT_COLORS)
assert reduced==merge(profile,tomllib.loads(unoccluded(manifest,outline=True,menu_edges=True)))
for bad, expected in [(standard,True),(srgb_tree,False),
        ({**srgb_tree,('chosen',):{'text-fixups':both+BALDUR_BGRA.encode()+b'\0'}},True),
        *(({**srgb_tree,('product',):{**srgb_product,key:product[key]}},True) for key in SRGB_COLORS)]:
    try:
        check(bad,outline=True,menu_edges=True,srgb=expected)
    except ValueError:
        continue
    raise AssertionError('Accepted a mismatched or forced color profile')
for edges,bgra in ((False,False),(True,True)):
    try:
        unoccluded(manifest,outline=True,menu_edges=edges,bgra=bgra,srgb=True)
    except ValueError:
        continue
    raise AssertionError('Unexpected sRGB option combination')
print('HES paired sRGB strings, unchanged pixel format selection, geometry and identity OK')

if '--system' in sys.argv:
    import hashlib, json, os, plistlib, subprocess, tempfile
    work = root/'private/d105-work'
    def verify_slice(image, relative, digest, expected):
        entry, = (e for e in json.loads((work/'layout.json').read_text())['entries']
                  if e['name'] == image)
        assert entry['sha256'] == profile['root'][image.lower()+'_image_sha256']
        start, length = entry['offset'], entry['bytes']
        assert start > 0 and length > 0 and not (start % 512 or length % 512)
        # Use the APFS slice in place. Never write out a second SystemOS image.
        with tempfile.TemporaryDirectory() as directory:
            dest = Path(directory)
            result = subprocess.check_output([
                'hdiutil','attach','-readonly','-nobrowse','-noautoopen','-noautofsck',
                '-imagekey','diskimage-class=CRawDiskImage','-section',f'{start//512},{length//512}',
                '-mountpoint',directory,'-plist',work/'hes-system.shngroot'])
            devices = plistlib.loads(result)['system-entities']
            dev = next(e['dev-entry'] for e in devices if 'dev-entry' in e)
            try:
                assert os.path.ismount(dest)
                binary = dest/relative
                assert binary.resolve(strict=True).is_relative_to(dest.resolve())
                with binary.open('rb') as f:
                    assert hashlib.file_digest(f,'sha256').hexdigest()==digest
                    matches=0
                    for field in OUTLINE+MENU_EDGES+MENU_HEIGHT:
                        name, offset, before, after = field.split(',')
                        if name!=binary.name:continue
                        assert len(before)==len(after) in (8,24,32)
                        f.seek(int(offset,16))
                        assert f.read(len(before)//2)==bytes.fromhex(before)
                        matches+=1
                    assert matches==expected
                print('26C5035r read-only',binary.name, matches,'original instructions OK')
            finally:
                subprocess.run(['hdiutil','detach',dev],check=True)
    verify_slice('SystemOS','System/Library/dyld/dyld_shared_cache_arm64e.03',
        'bc161753855e6f9646b5c1ef38c62c958e72e3bc34ec967c77c7372a7b3c3863',3)
    verify_slice('OS','System/Library/CoreServices/MenuBarAgent.app/Contents/MacOS/MenuBarAgent',
        '62793cce3f3a2466e5d83e1e1bc69b215dbed45b1f2b346db79260a1dafa03cf',6)

    verify_slice('SystemOS','System/Library/dyld/dyld_shared_cache_arm64e.01',
        'b954fa0249bb2c9ab5b3d7207bb05f4767bb70d3c675b3cab6a37aafc9c6c890',3)
