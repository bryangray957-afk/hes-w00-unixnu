"""Use the guest's own Wi-Fi location provider, permission prompts and preferences."""
from hashlib import sha256
from pathlib import Path
import os, plistlib, runpy
import hes_user_idle as idle

LABEL='com.apple.locationd'
DIR=idle.DIR
# The three boot experiments were omitted when the M6 image was made.
EXCLUDED={'com.apple.softwareupdateservicesd','com.apple.eyereliefd','com.apple.fairplayd.A2'}

def enabled():
    return (all(os.getenv(k)=='1' for k in ('HES_REUSE_M6','HES_ROOT_STAGE',
            'HES_BALDUR_DESKTOP','HES_IDLE_POWER','HES_EXTERNAL_SEED')) and os.getenv('HES_UFS_DATA')!='1')

def policies():
    labels=set(runpy.run_path(str(Path(__file__).with_name('prepare-hes-bootjobs.py')))['DISABLED'])
    assert EXCLUDED<labels
    old={k:True for k in (labels-EXCLUDED)|{'com.apple.coresymbolicationd'}}
    original=plistlib.dumps(old)
    assert len(old)==29 and len(original)==1514 and sha256(original).hexdigest()==idle.BASE
    assert old.pop(LABEL) is True and idle.POLICY.items()<=old.items()
    # Removing an override lets the stock job decide when to start. Never
    # grant CoreLocation permission or change the user's location switch.
    return original,plistlib.dumps(old)

def header():
    _,new=policies()
    return ('static const unsigned char hes_location_jobs[]={'+','.join(map(str,new))+'};\n'
            '#include "hes-location.h"\n')

def verify_seed(m):
    p=m/DIR/'disabled.plist'
    assert p.resolve()==p and p.read_bytes()==policies()[0]
    data=m/'private/var/db/locationd'
    assert data.resolve()==data and data.is_dir()
    st=data.stat()
    assert (st.st_uid,st.st_gid)==(205,205) and not st.st_mode&0o022

def check_guest(m):
    for group,label,program,jobhash,exehash in (
        ('Daemons',LABEL,'/usr/libexec/locationd',
         '4716e18824feaada00c4fbed57e3763f805fdd628103c5305cf9d90b3778d0cf',
         'cc1ee770c3cfa686d24ff9546d4fd2a6879ff2b71e78f32ecbbb2f0088077c0b'),
        ('Daemons','com.apple.airportd','/usr/libexec/airportd',
         '6ffa61ac7a099e71f1e92543010662c6e51af3b08357231a67124803731839cb',
         '3b1456302fd3a42859dad225f1ee5349ab3c6c53058f9347878da7a2beb0686f'),
        ('Agents','com.apple.CoreLocationAgent',
         '/System/Library/CoreServices/CoreLocationAgent.app/Contents/MacOS/CoreLocationAgent',
         '61f7f0cd92d0f2cbb4819a24ba4447dea1f3d3f7c75a8339d7371f233e1edeca',
         '17661fe7c0bb5d72fb3f33375988b34bbb1e7352ee7301a2ff1cef88edb5031c')):
        path=m/('System/Library/Launch'+group)/(label+'.plist')
        binary=m/program.lstrip('/')
        for file,expected in ((path,jobhash),(binary,exehash)):
            assert file.resolve()==file and sha256(file.read_bytes()).hexdigest()==expected,file.name
        job=plistlib.loads(path.read_bytes())
        assert job['Label']==label and not job.get('Disabled')
        assert (job.get('Program') or job['ProgramArguments'][0])==program
        if label==LABEL:
            assert job['UserName']=='_locationd' and 'com.apple.locationd.desktop.registration' in job['MachServices']
    print('HES stock locationd, airportd and CoreLocationAgent verified')

def verify_shim(shim):
    if enabled():
        assert policies()[1] in shim and idle.BASE.encode() in shim and b'GPU PROBE HES WLANLOC' in shim
    else:
        assert b'GPU PROBE HES WLANLOC' not in shim
