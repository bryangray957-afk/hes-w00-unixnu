"""Replay the shell and kernel selection gate without opening any UI or rebooting."""
from pathlib import Path
import os, subprocess, tempfile

directory=Path(__file__).resolve().parent
src=(directory/'guest-fastboot.command').read_text()
subprocess.run(['/bin/sh','-n','-c',src],check=True)
assert '.hes-fastboot-once' not in src
app=(directory.parent/'daily/HesBootMenu.m').read_text()
assert app.index('[alert addButtonWithTitle:@"取消"]') < app.index('[alert addButtonWithTitle:@"重启到 Fastboot"]')
assert app.index('runModal]!=NSAlertSecondButtonReturn') < app.index('return destination(1)')
assert '30*NSEC_PER_SEC' in app and 'sysctlbyname("kern.hes_menu_destination"' in app
with tempfile.TemporaryDirectory() as td:
    base=Path(td)
    mock=base/'mock'
    mock.write_text('''#!/bin/sh
if [ "$#" = 0 ]; then
    case "$MODE" in cancel|timeout) exit 2;; reject) exit 1;; *) echo arm >> "$HOME/mock.calls";; esac
elif [ "$1" = --cancel ]; then
    echo clear >> "$HOME/mock.calls"
elif [ "$2" = 'tell application "System Events" to get its name' ]; then
    [ "$MODE" != deny ]
elif [ "$2" = 'tell application "System Events" to restart' ]; then
    echo request >> "$HOME/mock.calls"
    [ "$MODE" != failed ]
else exit 3; fi
''')
    mock.chmod(0o700)
    script=src.replace('/usr/bin/osascript','"$HOME/mock"').replace('/Users/hes','"$HOME"').replace('$(/usr/bin/id -u)','501')
    script=script.replace('/private/var/ngpu/bin/hes-fbmenu','"$HOME/mock"')
    assert 'osascript' not in script and script.count('"$HOME/mock"')==3
    marker=base/'.hes-fastboot-once'
    marker.mkdir(mode=0o700)
    calls=base/'mock.calls'
    for mode in ('cancel','timeout','deny','reject','failed','ok'):
        ret=subprocess.run(['/bin/sh','-c',script],env={'HOME':td,'MODE':mode})
        assert ret.returncode==int(mode in ('deny','reject','failed')),mode
        assert marker.is_dir()
        assert calls.exists()==(mode in ('failed','ok')),mode
        if calls.exists():
            assert calls.read_text()=='arm\nrequest\n'+('clear\n' if mode=='failed' else '')
            calls.unlink()
    patch=(directory.parent/'patches/xnu/hes-desktop-fastboot.patch').read_text()
    assert '.hes-fastboot-once' not in patch
    fn=patch[patch.index('+static uint64_t hes_menu_ticket;'):patch.index('\n uint32_t system_inshutdown')]
    code='\n'.join(x[1:] for x in fn.splitlines() if x.startswith('+'))
    test=r'''#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
enum {RB_HALT=1,RB_UPSDELAY=2,RB_PANIC=4,RB_QUICK=8,RB_NOSYNC=16,VNODE_LOOKUP_NOFOLLOW_ANY=8,
      CS_VALID=1,CS_RUNTIME=2,CS_GET_TASK_ALLOW=4,CS_DEBUGGED=8};
typedef int vnode_t,vfs_context_t;
#define NULLVP 0
#define NSEC_PER_SEC 1000000000ull
static int enabledFlag=1,missing,identity=1,regular=1,valid=1,err,cs=3,held;
static uint64_t ticks=1234;
struct vnode_attr {int va_uid,va_mode,va_nlink;};
static struct vnode_attr base={0,0755,1};
static struct Request {int *newptr;size_t newlen;} r;
#define SYSCTL_HANDLER_ARGS (struct Request *req)
#define SYSCTL_IN(req,p,n) (memcpy(p,(req)->newptr,n),err)
#define SYSCTL_PROC(...)
#define PE_parse_boot_argn(k,p,s) (*(p)=enabledFlag)
#define current_proc() 1
#define proc_selfcsflags() cs
#define cs_valid(p) valid
#define proc_getexecutablevnode(p) (held+=!!identity,identity)
#define vfs_context_current() 1
#define vnode_lookup(path,f,p,ctx) (strcmp(path,"/private/var/ngpu/bin/hes-fbmenu")||missing?1:(*p=1,held++,0))
#define VATTR_INIT(p) ((void)0)
#define VATTR_WANTED(p,a) ((void)0)
#define VATTR_IS_SUPPORTED(p,a) 1
#define mach_continuous_time() ticks
#define absolutetime_to_nanoseconds(x,p) (*(p)=(x))
#define vnode_isreg(v) regular
#define vnode_getattr(v,p,c) (*(p)=base,0)
#define vnode_put(v) (--held)
'''+code+r'''
static int select_mode(int value){r.newptr=&value;r.newlen=sizeof value;int rc=hes_menu_request(&r);assert(!held);return rc;}
int main(void){
 assert(!hes_fastboot_requested(0));
 assert(!select_mode(1) && hes_fastboot_requested(0) && !hes_fastboot_requested(0));
 for(int flag=1;flag<=16;flag*=2){
    assert(!select_mode(1) && !hes_fastboot_requested(flag) && !hes_fastboot_requested(0));
 }
 enabledFlag=0;assert(select_mode(1)==EPERM);enabledFlag=1;
 assert(EPERM==hes_menu_request(&(struct Request){0,0}));
 assert(select_mode(-1)==EINVAL && select_mode(2)==EINVAL);
 missing=1;assert(select_mode(1)==EPERM);missing=0;
 regular=0;assert(select_mode(1)==EPERM);regular=1;
 valid=0;assert(select_mode(1)==EPERM);valid=1;
 for(cs=0;cs<16;cs++)if(cs!=3)assert(select_mode(1)==EPERM);
 cs=3;
 identity=2;assert(select_mode(1)==EPERM);identity=0;assert(select_mode(1)==EPERM);identity=1;
 base.va_uid=501;assert(select_mode(1)==EPERM);base.va_uid=0;
 base.va_mode=0775;assert(select_mode(1)==EPERM);base.va_mode=0755;
 base.va_nlink=2;assert(select_mode(1)==EPERM);base.va_nlink=1;
 err=EFAULT;assert(select_mode(1)==EFAULT);err=0;
 assert(!hes_fastboot_requested(0));
 assert(!select_mode(1) && !select_mode(0) && !hes_fastboot_requested(0));
 assert(!select_mode(1));ticks+=45*NSEC_PER_SEC;assert(!hes_fastboot_requested(0));
 assert(!select_mode(1));ticks+=45*NSEC_PER_SEC-1;assert(hes_fastboot_requested(0));
 assert(!select_mode(1));--ticks;assert(!hes_fastboot_requested(0));
}'''
    subprocess.run([os.getenv('CC','clang'),'-x','c','-fsanitize=address,undefined','-','-o',base/'test'],input=test,text=True,check=True)
    subprocess.run([base/'test'],check=True)
print('HES signed Fastboot UI, denied impostor, marker ignored, cancellation, one-shot, expiry and restart flags OK')
