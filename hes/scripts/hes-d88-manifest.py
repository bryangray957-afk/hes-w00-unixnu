"""Describe this RAM-only diagnostic boot set. No Apple ticket or verified-root claim."""
from pathlib import Path
import os
rev = os.environ.get('HES_REV', '88')
assert rev in ('88', '89', '90', '91', '92', '93', '94', '95', '96', '97', '98', '99', '100', '101', '102', '103', '104', '107','108','110','111','112','113','114','115','116','117','118','119','120','121','122','124','125','126','127','128','129','130','131','132','133','134','135','136','137','138','139','141','142','143','144','145','146','147','148','149','150','151','152','153','154','155','156','157','159','164','165','166','167','168','169','170','171','172','173','174','175','176','177','178','179','180','181','182','183','184','185','186','187','188','189','190','191','192','193','194','195','196','197','198','199','200','201','202','203','204','205','206','207','208','209','210','211','212','213','214','215','216','217','218','219','220','221','222','223','224','225','226','227','228','229','230','231','232','233','234','235','236','237','238','239','240','241','242','243')
import hashlib, json, plistlib, shutil, sys
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'upstream/kits/XnuPrelink'))
from kc_image import Image
w=root/f'private/d{rev}-work'
def personalities(data):
    image=Image(data)
    s=next(s for s in image.segments if s['name']=='__PRELINK_INFO')
    info=plistlib.loads(data[s['fileoff']:s['fileoff']+s['filesize']].split(b'\0')[0])
    return {e['CFBundleIdentifier']:e['IOKitPersonalities'] for e in info['_PrelinkInfoDictionary']
            if e.get('CFBundleIdentifier') in ('com.apple.security.Image4','com.apple.security.AppleImage4')}
raw=(Path(os.environ.get('HES_KERNELCACHE',root/'private/d12-work/mac17j'))).read_bytes()
assert hashlib.sha256(raw).hexdigest()=='d1003b5143ffd88439b4d45b6017f587171cfe6855660bed05370a2ea5db9fe9'
expected=personalities(raw)
assert len(expected)==2 and personalities((w/'kernel.macho').read_bytes())==expected
print('Both original Image4 personalities match mac17j')
domain='HES-W00.RAMDiagnostic.v1'
files={n:hashlib.sha384((w/n).read_bytes()).hexdigest() for n in ('kernel.macho','root.img','trust.bin')}
manifest=json.dumps(dict(domain=domain,sha384=files),sort_keys=True,separators=(',',':')).encode()
board=w/'hes'

if os.getenv('HES_DAILY')=='1':
    if rev!='121':raise ValueError('HES desktop revision')
    from hes_board import write
    from hes_sources import stage
    stage(board)
    write(w,board,manifest)
else:
    from legacy.manifest import write
    shutil.copytree(root/'hes',board,dirs_exist_ok=True,symlinks=True)
    write(w,board,rev,manifest)
