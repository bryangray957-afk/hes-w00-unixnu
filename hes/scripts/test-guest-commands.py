"""Verify user ownership and executable mode after installation, not just embedding."""
import os
from pathlib import Path
import re
import stat
import subprocess
import tempfile

import hes_user_idle
from hashlib import sha256
from hes_large_seed import FB, M6_FB_SIZE, M6_FB_SHA

base=Path(__file__).resolve().parent
scripts={
    'hes_power_reader':'guest-power.command',
    'hes_lighting':'guest-lighting.command',
    'hes_bluetooth':'guest-bluetooth.command',
    'hes_refresh':'guest-refresh.command',
    'hes_device':'guest-device.command',
    'hes_devices':'guest-devices.command',
    'hes_transfer':'guest-transfer.command',
}
calls=re.findall(r'"([^"]+\.command)","(\.hes-[a-z]+\.tmp)",(hes_\w+),sizeof \3,0\);',
                 (base/'hes-boot-addon.py').read_text())
assert len(calls)==len(scripts) and {v for _,_,v in calls}==scripts.keys()
assert ('蓝牙状态.command','.hes-bt.tmp','hes_bluetooth') in calls
assert ('蓝牙设备.command','.hes-devices.tmp','hes_devices') in calls
with tempfile.TemporaryDirectory() as folder:
    work=Path(folder).resolve()
    desk=work/'Desktop'
    desk.mkdir(mode=0o700)
    menu=(base/'guest-fastboot.command').read_bytes()
    assert menu.startswith(b'#!/bin/sh\n') and b'.hes-fastboot-once' not in menu
    assert b'hes_checked_install(menuDir,"'+FB.name.encode()+b'","'+b'.hes-fbmenu.tmp"' in (base/'hes-boot-addon.py').read_bytes()
    if 'HES_TEST_M6_FB' in os.environ:
        original=Path(os.environ['HES_TEST_M6_FB']).read_bytes()
        assert len(original)==M6_FB_SIZE and sha256(original).hexdigest()==M6_FB_SHA
    else:
        # The immutable M6 file is verified by preflight. No seed needed here.
        original=b'x'*M6_FB_SIZE
    (desk/FB.name).write_bytes(original)
    (desk/FB.name).chmod(0o700)
    code=['#include "retire-controls.h"','#include <assert.h>',
          '#define HES_POWER_READER 1','#define HES_LIGHTING 1','#define HES_GUEST_REFRESH 1']
    for sym,file in scripts.items():
        data=(base/file).read_bytes()
        assert data.startswith(b'#!/bin/zsh -f\n')
        code.append('static const unsigned char '+sym+'[]={'+','.join(map(str,data))+'};')
    # The host need not be uid 501 or group 20. Substitute only those two
    # identities in the test directory, keep real file and chmod operations.
    code.append(r'''
#define HES_AVC_CHART 1
static const unsigned char hes_avc_chart[]={0,1,2,3};
static unsigned owners;
static int test_owner(int fd,uid_t uid,gid_t group){
    struct stat st;
    assert(!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==getuid());
    assert(uid==501 && group==20);
    ++owners;
    return 0;
}
#define fchown test_owner
''')
    code.append(hes_user_idle.header(False).replace('owner==501','owner==getuid()'))
    code.append('#include "hes-checked-install.h"')
    code.append('static const unsigned char menu[]={'+','.join(map(str,menu))+'};')
    code.append('int main(int argc,char **argv){assert(argc==2);(void)hes_retire_controls;(void)hes_user_idle;')
    for name,tmp,sym in calls:
        cmd=f'hes_install_once(argv[1],getuid(),"{name}","{tmp}",{sym},sizeof {sym},0)'
        code.append(f'assert({cmd});assert(!{cmd});')
    code.append('int d=open(argv[1],O_DIRECTORY|O_RDONLY);assert(d>=0);')
    replace=(f'hes_checked_install(d,"{FB.name}",".hes-fbmenu.tmp",getuid(),getgid(),0700,'
             f'{M6_FB_SIZE},"{sha256(original).hexdigest()}",menu,sizeof menu)')
    code.append(f'assert({replace});assert(!{replace});close(d);')
    code.append(r'''
    assert(owners==7);
    assert(hes_install_once(argv[1],getuid(),"test.plist",".test.tmp",hes_agent_plist,sizeof hes_agent_plist,0));
    assert(owners==7);
    assert(hes_install_once(argv[1],getuid(),"离线播放测试.mp4",".hes-chart.tmp",hes_avc_chart,sizeof hes_avc_chart,0));
    assert(!hes_install_once(argv[1],getuid(),"离线播放测试.mp4",".hes-chart.tmp",hes_avc_chart,sizeof hes_avc_chart,0));
    assert(owners==8);
    return 0;
}
''')
    source=work/'check.c'
    source.write_text('\n'.join(code))
    exe=work/'check'
    subprocess.run([os.getenv('CC','clang'),'-std=gnu17','-Wall','-Werror','-O1','-I',base,source,'-o',exe],check=True)
    subprocess.run([exe,desk],check=True)
    for name,tmp,sym in calls:
        entry=desk/name
        assert not (desk/tmp).exists()
        assert entry.read_bytes()==(base/scripts[sym]).read_bytes()
        assert stat.S_IMODE(entry.stat().st_mode)==0o700 and os.access(entry,os.X_OK),name
        subprocess.run(['/bin/zsh','-fn',entry],check=True)
    assert stat.S_IMODE((desk/'test.plist').stat().st_mode)==0o644
    clip=desk/'离线播放测试.mp4'
    assert stat.S_IMODE(clip.stat().st_mode)==0o600 and clip.read_bytes()==bytes(range(4))
    assert not (desk/'.hes-chart.tmp').exists()
    assert not (desk/'.hes-fbmenu.tmp').exists() and (desk/FB.name).read_bytes()==menu
    assert stat.S_IMODE((desk/FB.name).stat().st_mode)==0o700
    subprocess.run(['/bin/sh','-n',desk/FB.name],check=True)
print('HES 8 desktop actions including Fastboot: owner, 0700, shell syntax and exclusive install OK')
