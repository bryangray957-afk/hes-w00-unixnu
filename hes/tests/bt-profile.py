# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the HES XNU per-service UART selection code in a host-only fixture."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys

preamble = r'''
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <assert.h>
#define EXECUTABLE_KEY "executable_path="
#undef CAST_USER_ADDR_T
#define CAST_USER_ADDR_T(x) (x)
#define UIO_SYSSPACE 1
#define TRUE 1
static const char *configured;
static int PE_parse_boot_arg_str(const char *name,char *out,size_t n){
    assert(!strcmp(name,"exec-env"));
    if(!configured)return 0;
    assert(strlen(configured)<n);strcpy(out,configured);return 1;
}
struct image {
    const char *ip_strings;
    char *ip_endargv,*ip_strendp;
    size_t ip_argspace,ip_envc;
};
static int exec_add_user_string(struct image *p,const char *s,int seg,int count){
    assert(seg==UIO_SYSSPACE && count==TRUE);
    size_t n=strlen(s)+1;
    if(n>p->ip_argspace)return E2BIG;
    memcpy(p->ip_strendp,s,n);p->ip_strendp+=n;
    p->ip_argspace-=n;
    return 0;
}
static int run(struct image *imgp){
    const size_t new_ptr_size=8;
    int error=0;
'''
cases = r'''
bad:
    return error;
}
#define DAEMON EXECUTABLE_KEY "/usr/sbin/bluetoothd"
#define ROUTE "BT_HCI_TRANSPORT=H4BC:POSIX"
static void check(const char *path,const char *env,size_t n,size_t cap,
                  int status,size_t count,const char *expected,size_t size){
    char store[256];assert(n+cap<=sizeof(store));memcpy(store,env,n);
    struct image img={path,store,store+n,cap,0};
    assert(run(&img)==status);
    assert(!memcmp(store,env,n));
    if(status)return;
    assert(img.ip_envc==count && img.ip_argspace==cap-8*count-size);
    assert(img.ip_strendp==store+n+size && !memcmp(store+n,expected,size));
}
#define none(path,s) check(path,s,sizeof(s),128,0,0,"",0)
int main(int argc,char **argv){
    (void)argv;
    if(argc>1){
        configured="bluetoothd:A=B,C=D";
        check(DAEMON,"",0,128,0,2,"A=B\0C=D",8);
        none(EXECUTABLE_KEY "/usr/sbin/BlueTool","X=1");
        return 0;
    }
    none(EXECUTABLE_KEY "/usr/sbin/BlueTool","X=1");
    none(EXECUTABLE_KEY "/tmp/bluetoothd","X=1");
    none(EXECUTABLE_KEY "/usr/sbin/bluetoothd-helper","X=1");
    none(DAEMON,"X=1\0BT_HCI_TRANSPORT=explicit\0Y=2");
    none(DAEMON,"BT_HCI_TRANSPORT=");
#if HES_M6_SYSTEM_BT
    check(DAEMON,"",0,sizeof(ROUTE)+8,0,1,ROUTE,sizeof(ROUTE));
    check(DAEMON,"BT_HCI_TRANSPORT_EXTRA=1",sizeof("BT_HCI_TRANSPORT_EXTRA=1"),
          128,0,1,ROUTE,sizeof(ROUTE));
    check(DAEMON,"",0,sizeof(ROUTE)+7,E2BIG,0,"",0);
    check(DAEMON,"",0,0,E2BIG,0,"",0);
#else
    none(DAEMON,"X=1");
#endif
    return 0;
}
'''
def run(src):
    with TemporaryDirectory() as tmp:
        f=Path(tmp)/"kern_exec.c"
        f.write_bytes(Path(src).read_bytes())
        if "bluetoothd:BT_HCI_TRANSPORT=" not in f.read_text():
            subprocess.run(["patch","-s","-f",f,"hes/patches/xnu/hes-hamilton-uart.patch"],check=True)
        source=f.read_text()
        start=source.index("\t{\n\t\tstatic char exec_env[256];")
        end=source.index("\n\t}\n",start)+3
        f.write_text(preamble+source[start:end]+cases)
        program=Path(tmp)/"env"
        for mode in ("0","1"):
            subprocess.run(["xcrun","clang","-std=c11","-Wall","-Wextra","-Werror","-O1",
                "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                "-DHES_M6_SYSTEM_BT="+mode,f,"-o",program],check=True)
            subprocess.run([program],check=True)
            subprocess.run([program,"override"],check=True)
    print("HES M6 Hamilton service path, isolation, explicit overrides and space limits OK")

if __name__=="__main__":
    run(sys.argv[1])
