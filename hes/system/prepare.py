"""Stage HES system volumes from the local build-matched restore archive."""
import os, sys, tomllib, json
from pathlib import Path
from types import SimpleNamespace
os.umask(0o077)
root=Path(__file__).resolve().parents[2]
work=root/'private/d105-work'
work.mkdir(exist_ok=True)
os.environ['PATH']=str(work/'bin')+':'+os.environ['PATH']
sys.path.insert(0,str(root/'upstream/scripts'))
from unixnu.ipsw import Ipsw
profile=tomllib.loads((root/'upstream/profiles/os/macos-27.3-26C5035r/profile.toml').read_text())
source=Path(os.getenv('HES_IPSW',Path.home()/'Downloads/UniversalMac_27.3_26C5035r_Restore.ipsw'))
ipsw=Ipsw(SimpleNamespace(board=profile,out_root=work),str(source))
parts=['StaticTrustCache','Cryptex1,SystemTrustCache','Cryptex1,AppTrustCache','Cryptex1,AppOS','Cryptex1,SystemOS','OS']
(work/'components.json').write_text(json.dumps({k:ipsw.info(k) for k in parts},indent=2))
for k in parts[:3]: ipsw.extract(k)
for k in parts[3:]: print(k, ipsw.disk_image(k))
