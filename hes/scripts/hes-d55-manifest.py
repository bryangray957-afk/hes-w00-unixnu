"""Describe this RAM-only diagnostic boot set. No Apple ticket or verified-root claim."""
from pathlib import Path
import hashlib, json, plistlib, shutil, sys, tomllib
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'upstream/kits/XnuPrelink'))
from kc_image import Image
w=root/'private/d55-work'
def personalities(data):
    image=Image(data)
    s=next(s for s in image.segments if s['name']=='__PRELINK_INFO')
    info=plistlib.loads(data[s['fileoff']:s['fileoff']+s['filesize']].split(b'\0')[0])
    return {e['CFBundleIdentifier']:e['IOKitPersonalities'] for e in info['_PrelinkInfoDictionary']
            if e.get('CFBundleIdentifier') in ('com.apple.security.Image4','com.apple.security.AppleImage4')}
raw=(root/'private/d12-work/mac17j').read_bytes()
assert hashlib.sha256(raw).hexdigest()=='d1003b5143ffd88439b4d45b6017f587171cfe6855660bed05370a2ea5db9fe9'
expected=personalities(raw)
assert len(expected)==2 and personalities((w/'kernel.macho').read_bytes())==expected
print('Both original Image4 personalities match mac17j')
domain='HES-W00.RAMDiagnostic.v1'
files={n:hashlib.sha384((w/n).read_bytes()).hexdigest() for n in ('kernel.macho','root.img','trust.bin')}
manifest=json.dumps(dict(domain=domain,sha384=files),sort_keys=True,separators=(',',':')).encode()
digest=hashlib.sha384(manifest).hexdigest()
board=w/'hes'
shutil.copytree(root/'hes',board,dirs_exist_ok=True,symlinks=True)
cfg=board/'board.toml'
text=cfg.read_text().replace('HES-W00 D45','HES-W00 D55')
assert 'boot-manifest-hash' not in text and 'owner-boot-manifest-domain' not in text
text+=f'\n[adt.chosen.string]\nowner-boot-manifest-domain = "{domain}"\n[adt.chosen.bytes]\nboot-manifest-hash = "{digest}"\n'
tomllib.loads(text)
cfg.write_text(text)
(w/'ram-manifest.json').write_bytes(manifest)
