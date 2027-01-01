"""Use Sheng's matching native Wi-Fi client on macOS. No preloaded networks."""
from pathlib import Path
import argparse,hashlib,json,os,plistlib,re,shutil,subprocess,sys

root=Path(__file__).resolve().parents[2]
work=Path(os.environ["HES_DAILY_WORK"]).resolve(strict=True)
component=work/"wifi"
out=work/"supplicant"
out.mkdir(exist_ok=True)
args=argparse.Namespace(target="macos27",page_size="4096")
assert (work/'ath/source.commit').read_text().strip()==subprocess.check_output(
    ['git','-C',root/'sheng/drivers/Ath12kWifi','rev-parse','HEAD'],text=True).strip()
assert (component/'include/nw_control.h').read_bytes()==(root/'sheng/drivers/Ath12kWifi/include/nw_control.h').read_bytes()
# Use the component's userspace builder and its launchd contract. The HES
# firmware is supplied separately. Never stage a join file or stored SSID.
builder=root/'sheng/scripts/build-wifi-userspace.py'
code=builder.read_text()
code=code[code.index('macos = args.target == "macos27"'):code.index('files = [path for name in')]
assert code.count('/private/var/ngpu/')==2
code=code.replace('/private/var/ngpu/','/private/var/hes-wifi/')
# Use the platform toolchain, without inheriting kernel warning overrides.
os.environ.pop('CCC_OVERRIDE_OPTIONS',None)
os.environ.pop('UNIXNU_WIFI_JOIN',None)
os.environ['PATH']=os.pathsep.join(['/usr/bin','/bin','/usr/sbin','/sbin',str(Path(sys.executable).parent)])
exec(compile(code,str(builder),'exec'))
assert job['ProgramArguments'][:3]==['/private/var/hes-wifi/bin/unixnu-wpa_supplicant','-Dsheng','-ien0']
assert job['UserName']=='root' and job['KeepAlive'] and job['RunAtLoad']
cdhash=match[1]
if os.getenv('HES_REUSE_M6')=='1':
    sys.path.insert(0,str(root/'hes/scripts'))
    from hes_external import reuse_m6_client
    cdhash=reuse_m6_client(work)
(out/'trust.json').write_text(json.dumps({'cdhash':cdhash})+'\n')
print('Verified native macOS Wi-Fi client',cdhash)
