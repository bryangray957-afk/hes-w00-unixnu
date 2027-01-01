"""Compile the actual HES load probes against synthetic syscall arguments."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = next(root.glob('upstream/out/hes/*/hes_macos/tree/.cache/xnu-work/bsd/dev/arm/systemcalls.c')).read_text()
start = source.index('/* HES: observe only.')
block = source[start:source.index('if (!strcmp(child_name, "opendirectoryd"))', start)]
codes = sorted(set(re.findall(r'SYS_\w+', block)))
header = 'enum {' + ','.join(codes) + '};\n'
header += 'const char *syscallnames[]={' + ','.join('"' + c[4:] + '"' for c in codes) + '};\n'
fixture = r'''
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef size_t vm_size_t;
static unsigned hes_gpu_fd_pid[1024];
static unsigned hes_load_status[8];
static unsigned hes_loader_state;
static char hes_loader_result[96];
static char output[96];
static void hes_record(const char *s) { strlcpy(output,s,sizeof(output)); }
static int copyinstr(user_addr_t p, char *dst, size_t n, size_t *len) {
    if (!p) return EFAULT;
    *len=strlcpy(dst,(const char *)p,n);
    return *len>=n ? ENAMETOOLONG : 0;
}
static int copyin(user_addr_t p, void *dst, size_t n) {
    if (!p) return EFAULT;
    memcpy(dst,(void *)p,n);
    return 0;
}
static void emit(const char *child_name,int code,int error,uintptr_t a,uintptr_t b,uintptr_t n) {
    struct args {uintptr_t uu_arg[3];} args={{a,b,n}}, *uthread=&args;
    int pid=105,syscode=code;
    output[0]=0;
''' + block + r'''
}
int main(void) {
    const char *ws="WindowServer", *helper="apfs_boot_util";
    int fd=20;
    hes_gpu_fd_pid[fd]=105;
    emit(ws,SYS_map_with_linking_np,22,(uintptr_t)&fd,2,0);
    assert(strstr(output,"GPU LINK 105 regions=2 err=22"));
    for(int i=-1;i<=1024;i++) {
        if(i==20) continue;
        emit(ws,SYS_map_with_linking_np,0,(uintptr_t)&i,1,0);
        assert(!*output);
    }
    hes_gpu_fd_pid[20]=106;
    emit(ws,SYS_map_with_linking_np,0,(uintptr_t)&fd,1,0);
    assert(!*output);
    assert(hes_load_status[6]==1 && hes_load_status[7]==22);
    emit("authd",SYS_open,ENOENT,(uintptr_t)"auth.db",0,0);
    assert(hes_load_status[2]==1 && !hes_load_status[3]);
    emit("authd",SYS_openat,EACCES,0,(uintptr_t)"/private/var/db/auth.db-wal",0);
    assert(strstr(output,"authd db openat err=13") && !strstr(output,"/private"));
    emit("securityd_system",SYS_open,0,(uintptr_t)"/Library/Keychains/example",0,0);
    assert(strstr(output,"keychain") && !strstr(output,"example"));
    emit("authd",SYS_open,0,(uintptr_t)"/other",0,0);
    assert(!*output);
    emit("authd",SYS_pwrite,ENOSPC,0,0,0);
    assert(strstr(output,"other pwrite err="));
    assert(hes_load_status[3]==((1u<<28)|(SYS_openat<<16)|EACCES));
    assert(hes_load_status[4]==((4u<<28)|(SYS_pwrite<<16)|ENOSPC));
    assert(hes_load_status[5]==hes_load_status[3]);
    const char *msg="GPU PROBE access=0 ready=1";
    emit(helper,SYS_write,0,2,(uintptr_t)msg,strlen(msg));
    assert(!strcmp(output,msg));
    const char *started="GPU PROBE LOAD START", *loaded="GPU PROBE LOAD 1 CLASS 1";
    emit(helper,SYS_write,0,2,(uintptr_t)started,strlen(started));
    assert(!hes_loader_state);
    emit(helper,SYS_write,0,2,(uintptr_t)loaded,strlen(loaded));
    assert(hes_loader_state==2 && !strcmp(hes_loader_result,loaded));
    emit(helper,SYS_write,0,2,(uintptr_t)msg,96);
    assert(!*output);
    emit(helper,SYS_write,0,2,(uintptr_t)"unrelated text",14);
    assert(!*output);
    for(int i=0;i<47;i++){
        emit("authd",SYS_open,0,(uintptr_t)"authorization.plist",0,0);
        assert(strstr(output,"policy"));
    }
    emit("authd",SYS_open,0,(uintptr_t)"authorization.plist",0,0);
    assert(!*output);
    assert(hes_load_status[0]==48 && hes_load_status[1]==2);
    emit("authd",SYS_fsync,EIO,0,0,0);
    assert(strstr(output,"fsync err="));
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'load-probes'
    subprocess.run(['xcrun','clang','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],
                   input=header+fixture, text=True, check=True)
    subprocess.run([exe], check=True)
print('PASS: link fd, PID, redaction, helper filter, separate error and success limits')

# Exercise the exact generated helper logic without launching a system binary.
import ast
tree = ast.parse((root/'hes/scripts/hes-boot-addon.py').read_text())
variants = [ast.literal_eval(n.value) for n in ast.walk(tree)
            if isinstance(n, ast.Assign) and any(getattr(k,'id',None)=='probe' for k in n.targets)]
probe, = [s for s in variants if '--hes-metal-check' in s]
quiet, = [s for s in variants if '--hes-metal-check' not in s]
assert quiet.strip() == 'return 0;'
stub = r'''
#include <assert.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <spawn.h>
static int launches;
static int spawn_stub(pid_t *pid, const char *self, void *a, void *b, char **args, char **env) {
    assert(!a && !b && !*env && !strcmp(self,args[0]) && !strcmp(args[1],"--hes-metal-check") && !args[2]);
    ++launches;
    return EAGAIN;
}
static int ready_stub(const char *path) {return strstr(path,"NativeAdrenoMetal")!=NULL;}
#define posix_spawn spawn_stub
#define access(path,mode) 0
#define dlopen_preflight ready_stub
#define dlopen(path,mode) (argc==3 ? NULL : (void *)1)
#define dlsym(handle,name) (strcmp(name,"OBJC_CLASS_$_NativeAdrenoMetalDevice") ? NULL : (void *)2)
#define dlerror() "dlopen(long repeated path): test error"
static int phase(int argc, char **argv) {
''' + probe + r'''
}
int main(int argc, char **argv) {
    if(argc==2) return phase(argc,argv);
    char *first[]={"apfs_boot_util","1",NULL}, *second[]={"apfs_boot_util","2",NULL};
    assert(phase(2,first)==0 && launches==0);
    assert(phase(2,second)==0 && launches==1);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'probe'
    for ok in (True,False):
        c=stub if ok else stub.replace('(argc==3 ? NULL : (void *)1)', 'NULL')
        subprocess.run(['xcrun','clang','-fsanitize=address,undefined','-x','c','-','-o',exe],
                       input=c,text=True,check=True)
        assert b'LOAD SPAWN ERR' in subprocess.run([exe],capture_output=True,check=True).stderr
        result=subprocess.run([exe,'--hes-metal-check'],capture_output=True)
        assert result.returncode==int(not ok)
        assert (b'LOAD 1 CLASS 1' if ok else b'LOAD 0 CLASS 0 test error') in result.stderr
print('PASS: mount phase isolation, spawn failure, loader success and loader error detail')
