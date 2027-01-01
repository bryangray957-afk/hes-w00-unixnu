from pathlib import Path
import plistlib,re,subprocess,tempfile
args=plistlib.loads(Path('private/d61-work/job.plist').read_bytes())['ProgramArguments']
assert args[:4]==['/bin/bash','--noprofile','--norc','-c']
data=subprocess.check_output(args,env={'LC_ALL':'C'})
assert re.fullmatch(rb'D61 BASH \S+ PID \d+ SUM 42\n',data) and len(data)<64
base=next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/bsd'))
s=(base/'dev/arm/systemcalls.c').read_text()
w=s[s.index('/* D61: display'):s.index('/* D60: report')]
s=(base/'kern/kern_exit.c').read_text()
e=s[s.index('/* D61: retain'):s.index('/* D60: use')]
code=r'''
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
enum {SYS_write=4,SYS_write_nocancel=397};
static char out[11][80];
void hes_spawn_row(unsigned n,const char *s){assert(n>=8 && n<=10);strcpy(out[n],s);}
static int copyin(uintptr_t p,void *dest,size_t n){if(!p)return 1;memcpy(dest,(void*)p,n);return 0;}
void emit(int fd,const char *child_name,int error,const char *data,int n){
 int pid=3,code=SYS_write_nocancel;
 struct ctx {uintptr_t uu_arg[2];int uu_rval[1];} u={{fd,(uintptr_t)data},{n}},*uthread=&u;
''' + w + r'''
}
#define proc_getpid(p) 3
void finish(int rv){
 struct proc {const char *p_comm;} q={"bash"},*p=&q;
''' + e + r'''
}
int main(void){
 char buf[128];
 assert(fgets(buf,sizeof(buf),stdin));
 emit(1,"echo",0,buf,1);emit(3,"bash",0,buf,1);assert(!out[8][0]);
 emit(1,"bash",0,buf,strlen(buf));assert(strstr(out[8],"SUM 42 "));
 memset(buf,'X',128);emit(2,"bash",0,buf,128);assert(strlen(out[10])==71);
 emit(2,"bash",5,NULL,0);assert(strstr(out[10],"ERR 5"));
 finish(0);assert(strstr(out[9],"PID 3 EXIT 0 SIG 0"));
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/test','-'],input=code,text=True,check=True)
 subprocess.run([d+'/test'],input=data,check=True)
print('D61 host shell, output bounds, stream selection and exit OK')
