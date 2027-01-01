"""Offline tests only. Replace every osascript call before invoking the shell."""
import os,subprocess,tempfile
from pathlib import Path
src=Path(__file__).with_name('guest-fastboot.command').read_text()
subprocess.run(['/bin/sh','-n','-c',src],check=True)
with tempfile.TemporaryDirectory() as td:
    base=Path(td)
    dialog=src.split("<<'OSA'\n")[1].split('\nOSA\n')[0]
    assert 'default button "取消"' in dialog and 'giving up after 30' in dialog
    subprocess.run(['/usr/bin/osacompile','-o',str(base/'check.scpt'),'-'],input=dialog,text=True,check=True)
    mock=base/'mock'
    mock.write_text('''#!/bin/sh
if [ "$#" = 0 ]; then
    case "$MODE" in cancel) exit 1;; timeout) exit 0;; *) echo yes;; esac
elif [ "$2" = 'tell application "System Events" to get its name' ]; then
    [ "$MODE" != deny ]
elif [ "$2" = 'tell application "System Events" to restart' ]; then
    test -d "$HOME/.hes-fastboot-once" || exit 2
    echo request >> "$HOME/mock.calls"
    [ "$MODE" != failed ]
else exit 3; fi
''')
    mock.chmod(0o700)
    script=src.replace('/usr/bin/osascript','"$HOME/mock"').replace('/Users/hes','"$HOME"').replace('$(/usr/bin/id -u)','501')
    assert 'osascript' not in script and script.count('"$HOME/mock"')==3
    marker=base/'.hes-fastboot-once'
    calls=base/'mock.calls'
    for mode in ('cancel','timeout','deny','failed','ok'):
        ret=subprocess.run(['/bin/sh','-c',script],env={'HOME':td,'MODE':mode})
        assert ret.returncode==int(mode in ('deny','failed')),mode
        assert marker.exists()==(mode=='ok'),mode
        assert calls.exists()==(mode in ('failed','ok')),mode
        if calls.exists():
            assert calls.read_text()=='request\n'
            calls.unlink()
    assert marker.stat().st_mode&0o777==0o700
    patch=Path('hes/patches/xnu/hes-desktop-fastboot.patch').read_text()
    fn=patch[patch.index('+static bool',patch.index('+++ b/bsd/kern/kern_shutdown.c')):patch.index('\n uint32_t system_inshutdown')]
    code='\n'.join(x[1:] for x in fn.splitlines() if x.startswith('+'))
    test='''#include <stdbool.h>
#include <assert.h>
#include <sys/time.h>
#include <string.h>
enum {RB_HALT=1,RB_UPSDELAY=2,RB_PANIC=4,RB_QUICK=8,RB_NOSYNC=16,VNODE_LOOKUP_NOFOLLOW_ANY=8};
typedef int vnode_t,vfs_context_t;
#define NULLVP 0
static int config_enabled=1,missing,dir=1,attrerror,put;
struct vnode_attr {int va_uid,va_mode;struct timespec va_create_time;};
static struct vnode_attr base={501,0700,{100,0}};
#define PE_parse_boot_argn(k,p,s) (*(p)=config_enabled)
#define vfs_context_current() 1
#define vnode_lookup(path,f,p,ctx) (strcmp(path,"/Users/hes/.hes-fastboot-once")||missing)
#define VATTR_INIT(p) ((void)0)
#define VATTR_WANTED(p,a) ((void)0)
#define VATTR_IS_SUPPORTED(p,a) 1
#define microtime(p) ((p)->tv_sec=100)
#define vnode_isdir(v) dir
#define vnode_getattr(v,p,c) (*(p)=base,attrerror)
#define vnode_put(v) (++put)
'''+code+'''
int main(void){
 assert(hes_fastboot_requested(0)&&put==1);
 for(int flag=1;flag<=16;flag*=2) assert(!hes_fastboot_requested(flag));
 config_enabled=0;assert(!hes_fastboot_requested(0));config_enabled=1;
 missing=1;assert(!hes_fastboot_requested(0)&&put==1);missing=0;
 dir=0;assert(!hes_fastboot_requested(0));dir=1;
 attrerror=1;assert(!hes_fastboot_requested(0));attrerror=0;
 base.va_uid=0;assert(!hes_fastboot_requested(0));base.va_uid=501;
 base.va_mode=0755;assert(!hes_fastboot_requested(0));base.va_mode=0700;
 base.va_create_time.tv_sec=55;assert(!hes_fastboot_requested(0));
 base.va_create_time.tv_sec=56;assert(hes_fastboot_requested(0));
 base.va_create_time.tv_sec=101;assert(!hes_fastboot_requested(0));
 assert(put==8);
}'''
    subprocess.run(['xcrun','clang','-x','c','-','-o',str(base/'test')],input=test,text=True,check=True)
    subprocess.run([base/'test'],check=True)
print('Guest Fastboot dialog, mocked restart, cancellation, permission, expiry, ownership and shutdown flags OK')
