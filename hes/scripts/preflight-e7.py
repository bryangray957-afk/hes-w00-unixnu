"""Offline HES E7 release audit. No device or flash operations."""
from pathlib import Path
import hashlib, os, runpy, shutil, struct, subprocess, sys, tempfile, tomllib
import hes_lzma
if not __debug__: raise SystemExit('run without -O')
root=Path(__file__).resolve().parents[2]
os.chdir(root)
os.umask(0o077)
build=Path(sys.argv[1]).resolve()
assert (build/'status').read_text().strip()=='verified'
out=build/'hes-d121'
work=build/'d121-work'
release=build/'release'
release.mkdir(exist_ok=True)
def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
imgs={
 'HES-E7-boot_a.img':(out/'hes-w00-d121-debug-v4.img',(out/'SHA256SUMS').read_text().split()[0]),
 'HES-original-boot_a.img':(root/'private/boot-input/boot_a.img','565f1e43e9f817e3bb07a5c7629ba286c021d658ed8cdb2535ddc464c01c98b2')}
for name,(p,h) in imgs.items():
    assert digest(p)==h,name
    if not (release/name).exists():
        with p.open('rb') as src,(release/name).open('xb') as dst:shutil.copyfileobj(src,dst)
    assert digest(release/name)==h
stock=(release/'HES-original-boot_a.img').read_bytes()
assert len(stock)==96*1024**2 and stock[:8]==b'ANDROID!'
del stock
img=(release/'HES-E7-boot_a.img').read_bytes()
assert len(img)==0x2702000 and img[:8]==b'ANDROID!'
assert struct.unpack_from('<4I',img,8)==(0x2701000,0,0,1584)
assert struct.unpack_from('<I',img,40)==(4,) and img[1580:1584]==bytes(4)
assert img[4096:8192]==(out/'shim.bin').read_bytes()
assert img[8192:0x102000]==(out/'fd.prefix').read_bytes()
with tempfile.TemporaryDirectory() as td:
    t=Path(td)
    packed=t/'packed'
    packed.write_bytes(img[0x102000:])
    fat=t/'decoded.img'
    hes_lzma.decode(packed,fat)
    assert digest(fat)==digest(out/'decoded.img')
    def get(n):return subprocess.check_output(['mtype','-i',str(fat),'::EFI/UniXNU/'+n])
    cfg=tomllib.loads(get('unixnu.toml').decode())
    entry,=[x for x in cfg['entry'] if x['id']==cfg['boot']['default']]
    assert entry['type']=='xnu' and entry['path']=='Payloads/kernel.macho'
    assert entry['args'].split()==tomllib.loads((work/'hes/board.toml').read_text())['payload']['kernel_args']
    assert b'D121  E7' in get(entry['path'])
    assert get(entry['path'])==(work/'kernel.macho').read_bytes()
    assert get(entry['initrd'])==(work/'root.img').read_bytes()==Path('private/hes-data/data.dbr').read_bytes()
    adt=get(entry['path']+'.adt')
    assert hashlib.sha384((work/'owner-set.bin').read_bytes()).digest() in adt
    assert b'84581E99-85BE-4957-AC53-2947E887B3E4' in adt
    addon=t/'addon'
    addon.write_bytes(get(entry['path']+'.gpuaddon'))
    assert digest(addon)==digest(work/'bootshim.bin')
    rt=runpy.run_path('upstream/scripts/build-boot-runtime.py')
    hashes=rt['addon_hashes'](addon,t/'extracted')
    assert len(hashes)==1
    helper=(t/'extracted/bootshim/apfs_boot_util').read_bytes()
    for token in (b'HES OD seed status=', b'/System/Library/OpenDirectory/Configurations/Search.plist', b'/System/Volumes/Data/Library/Preferences'):
        assert token in helper,token
    original=Path('private/d105-work/system-trust.bin')
    assert digest(original)=='002db2e6ee9000c891bad43247bfa9c55ad6d3b2ee62e6c0b9e1965e78926da6'
    rt['script']('trust-append-module.py',original,t/'trust',*hashes)
    assert get(entry['path']+'.trustcache')==(t/'trust').read_bytes()==(work/'trust.bin').read_bytes()
    print('48 LZMA chunks, boot entry, args, OS kernel, RAM Data, root identity and trust cache OK',flush=True)
    (t/'private').mkdir()
    (t/'private/hes-d121').symlink_to(out,target_is_directory=True)
    subprocess.run([root/'private/shim-test/bin/python',root/'hes/scripts/test-shim-d88.py'],cwd=t,env=dict(os.environ,HES_REV='121'),check=True)
subprocess.run([sys.executable,'hes/scripts/check-hes-e1.py',build],check=True)
(release/'SHA256SUMS').write_text(''.join(f'{h}  {name}\n' for name,(_,h) in imgs.items()))
subprocess.run(['shasum','-a','256','-c','SHA256SUMS'],cwd=release,check=True)
