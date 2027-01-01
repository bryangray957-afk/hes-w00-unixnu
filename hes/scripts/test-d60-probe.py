"""Run D60's actual event formatters with synthetic syscall and exit records."""
from pathlib import Path
import subprocess,tempfile
base=next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/bsd'))
src=(base/'dev/arm/systemcalls.c').read_text()
write=src[src.index('/* D60: report'):src.index('if (pid == 1 && (code == SYS_guarded_open_np')]
src=(base/'kern/kern_exit.c').read_text()
end=src.index('proc_prepareexit(p, rv, perf_notify);')
exit_block=src[src.index('/* D60: use'):end]
code=r'''
#include <stdio.h>
#include <assert.h>
#include <string.h>
enum {SYS_write=4,SYS_writev=121,SYS_write_nocancel=397,SYS_writev_nocancel=412};
static char output[11][80];
void hes_spawn_row(unsigned i,const char *s){assert(i>=8 && i<=10);strcpy(output[i],s);}
void completion(const char *child_name, int code,int fd,int error){
 int pid=4;
 struct ctx { int uu_arg[1],uu_rval[1]; } u={{fd},{13}},*uthread=&u;
''' + write + r'''
}
#define proc_getpid(p) 4
void finish(const char *name,int rv){
 struct proc {const char *p_comm;} q={name},*p=&q;
''' + exit_block + r'''
}
int main(void){
 completion("xpcproxy",4,1,0); completion("echo",4,2,0); finish("other",0);
 assert(!output[8][0]&&!output[9][0]&&!output[10][0]);
 completion("echo",412,1,5);assert(strstr(output[8],"BYTES 0 ERR 5"));
 completion("echo",4,1,0); finish("echo",0);finish("xpcproxy",9);
 assert(strstr(output[8],"PID 4 STDOUT BYTES 13 ERR 0"));
 assert(strstr(output[9],"PID 4 EXIT 0 SIG 0"));
 assert(strstr(output[10],"SIG 9"));
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/probe','-'],input=code,text=True,check=True)
 subprocess.run([d+'/probe'],check=True)
print('D60 stdout and child exit filtering OK')
