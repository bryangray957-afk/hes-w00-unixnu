"""Run the HES OD filter extracted from the patched kernel against fake syscalls."""
from pathlib import Path
import subprocess, tempfile, re
root = Path(__file__).resolve().parents[2]
tree = next(root.glob('upstream/out/hes/*/*/tree'))
source = (tree/'.cache/xnu-work/bsd/dev/arm/systemcalls.c').read_text()
start = source.index('if (!strcmp(child_name, "opendirectoryd"))')
block = source[start:source.index('\n\tstatic unsigned hes_mac_success;',start)]
codes = sorted(set(re.findall(r'SYS_\w+',block)))
fixture = r'''
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
static char output[96];
static void hes_record(const char *s) {strlcpy(output,s,sizeof(output));}
static int copyinstr(user_addr_t p, char *dst, size_t n, size_t *len) {
 if (!p) return EFAULT;
 *len=strlcpy(dst,(const char *)p,n);
 return *len>=n ? ENAMETOOLONG : 0;
}
void emit(const char *child_name,int code,int error,const char *a,const char *b) {
 int pid=73,syscode=code;
 struct args {uintptr_t uu_arg[2];} args={{(uintptr_t)a,(uintptr_t)b}},*uthread=&args;
 output[0]=0;
'''
fixture += block + r'''
}
int main(void) {
 const char *od="opendirectoryd";
 emit(od,SYS_open,0,"/System/Library/OpenDirectory/Configurations/Search.plist",NULL);
 assert(!strcmp(output,"OD 73 open err=0 Configurations/Search.plist"));
 emit(od,SYS_openat,EACCES,NULL,"/private/var/db/dslocal/nodes/Default/users/example.plist");
 assert(strstr(output,"err=13 dslocal") && !strstr(output,"example"));
 emit(od,SYS_open,ENOENT,"/Library/Preferences/OpenDirectory/Configurations/Search.plist",NULL);
 assert(strstr(output,"err=2 OD override"));
 emit("other",SYS_open,0,"Search.plist",NULL); assert(!output[0]);
 emit(od,SYS_open,EIO,NULL,NULL); assert(strstr(output,"err=5 other"));
 emit(od,SYS_mmap,EINVAL,NULL,NULL); assert(strstr(output,"err=22"));
 emit(od,SYS_open,0,"/private/other",NULL); assert(!output[0]);
 for(int i=5;i<128;i++){emit(od,SYS_open,0,"Local.plist",NULL); assert(output[0]);}
 emit(od,SYS_open,0,"Local.plist",NULL); assert(!output[0]);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'od'
    header='enum {'+','.join(codes)+'};\nconst char *syscallnames[]={'+','.join('"'+c[4:]+'"' for c in codes)+'};\n'
    subprocess.run(['xcrun','clang','-fsanitize=address,undefined','-x','c','-','-o',exe],input=header+fixture,text=True,check=True)
    subprocess.run([exe],check=True)
print('OD path selection, redaction, errors and 128-event cap passed')
