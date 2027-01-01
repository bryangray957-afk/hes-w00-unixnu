"""Exercise only a private copy of the launch policy. No location queries."""
import os, plistlib, stat, subprocess, tempfile
from pathlib import Path
import hes_location as loc
import hes_user_idle as idle

old,new=loc.policies()
assert plistlib.loads(old)=={**plistlib.loads(new),loc.LABEL:True}
assert loc.LABEL not in plistlib.loads(new) and not any(x in new for x in (b'BSSID',b'LocationServicesEnabled'))
for key in ('HES_REUSE_M6','HES_BALDUR_DESKTOP','HES_EXTERNAL_SEED','HES_ROOT_STAGE','HES_IDLE_POWER'):
    os.environ[key]='1'
os.environ['HES_UFS_DATA']='1'
assert not loc.enabled()
os.environ['HES_UFS_DATA']='0'
assert loc.enabled()
here=Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as d:
    w=Path(d).resolve()
    s=w/'main.c'
    s.write_text('#include "retire-controls.h"\n'+idle.header(False)+loc.header()+r'''
int main(int argc,char **argv){
    (void)hes_retire_controls;
    if(argc!=3)return 3;
    if(atoi(argv[2]))(void)hes_user_idle(argv[1],getuid());
    return hes_location_jobs_restore(argv[1],getuid())?0:1;
}
''')
    subprocess.run(['xcrun','clang','-include','stdlib.h','-Wall','-Werror','-O2','-I',here,s,'-o',w/'run'],check=True)
    base=w/'policy'
    base.mkdir(mode=0o700)
    name=base/'disabled.plist'
    draft=base/'.hes-wlan-location.tmp'
    other=w/'untouched'
    other.write_bytes(old)
    other.chmod(0o644)
    def trial(ok=False):
        rc=subprocess.run([w/'run',base,str(int(ok))]).returncode
        assert rc==(0 if ok else 1)
    trial()
    name.symlink_to(other)
    trial()
    name.unlink()
    os.link(other,name)
    trial()
    name.unlink()
    name.write_bytes(old)
    name.chmod(0o666)
    trial()
    name.chmod(0o644)
    draft.symlink_to(other)
    trial()
    assert draft.is_symlink() and other.read_bytes()==old
    draft.unlink()
    assert name.read_bytes()==old
    # A different pre-existing choice, even of the same length, must win.
    edited=old.replace(b'com.apple.locationd',b'com.apple.unrelated')
    assert len(edited)==len(old) and edited!=old
    name.write_bytes(edited)
    trial()
    assert name.read_bytes()==edited
    name.write_bytes(old)
    trial(True)
    assert (base/idle.NAME).read_bytes()==idle.DATA
    assert name.read_bytes()==new and stat.S_IMODE(name.stat().st_mode)==0o644
    assert not draft.exists()
    trial()
    assert name.read_bytes()==new and other.read_bytes()==old
print('HES M6 launch policy: only locationd restored, permission store untouched, media policy retained')
