"""Exercise the patched syscall block with synthetic arm64 dyld and stack data."""
from pathlib import Path
import subprocess, tempfile
s = next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/bsd/dev/arm/systemcalls.c')).read_text()
block = s[s.index('/* D50: capture'):s.index('char child_name')]
code = r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <signal.h>
#define __kernel_data_semantics
#define SYS_exit 1
#define SYS_kill 37
#define SYS_abort_with_payload 521
#define SYS___pthread_kill 328
#define BTUINFO_INIT {0}
struct backtrace_user_info { int error; };
static uint64_t main_image = 0x100100000;
static uint64_t infos[] = { 1ULL << 32, (uintptr_t)&main_image };
static uintptr_t task_get_all_image_info_addr(int t) { return (uintptr_t)infos; }
#define current_task() 1
#define thread_tid(t) 42
static int copyin(uintptr_t a, void *b, size_t n) { memcpy(b,(void*)a,n); return 0; }
static unsigned backtrace_user(uintptr_t *f, unsigned n, void *c, struct backtrace_user_info *i) {
 for(unsigned j=0;j<n;j++) f[j]=main_image+j*4;
 return n;
}
static unsigned rows;
void hes_spawn_row(unsigned i,const char *s) {
 assert(i==rows++ && strlen(s)<78);
 if(!i) assert(strstr(s,"MAIN 100100000 FRAMES 24"));
 if(i==6) assert(!strcmp(s,"BT 20 100100050 100100054 100100058 10010005C"));
}
static void test(int pid,unsigned code,int sig) {
 struct { uint64_t uu_arg[2]; } args={{0,sig}}, *uthread=&args;
''' + block + '''
}
int main(void) {
 test(2,328,SIGABRT); test(1,328,0); test(1,5,SIGABRT);
 assert(!rows); test(1,328,SIGABRT); assert(rows==7);
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/check','-'],input=code,text=True,check=True)
    subprocess.run([d+'/check'],check=True)
print('D50 PID, signal, dyld base and 24 frame formatting OK')
