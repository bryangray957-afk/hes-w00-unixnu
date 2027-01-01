from pathlib import Path
import subprocess,tempfile
s=next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/osfmk/arm/arm_init.c')).read_text()
fn=s[s.index('void hes_early_line('):s.index('void arm_static_if_init(')]
fn=fn.replace('0xfc800000UL','(uintptr_t)fb')
code='''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
static uint32_t fb[2304][1440];
'''+fn+'''
#include <string.h>
int main(void){
 hes_trace_base=(uintptr_t)fb+0xc00000UL;
 hes_trace_active=1;
 hes_early_line(0,"D10 23 TTBR1 SET");
 assert(fb[2190][96]==0xff60ffffU);
 hes_trace_end();
 hes_trace_base=0;
 hes_early_line(0,"hidden");
 assert(hes_seq==1);
 hes_trace_base=(uintptr_t)fb+0xa00000UL;
 hes_user_row(0,"EARLY");
 hes_trace_active=2;
 for(unsigned slot=0;slot<4;slot++)hes_user_row(slot,"PID1");
 hes_user_row(4,"OUT OF RANGE");
 hes_console_bytes("ABC",3);
 hes_console_bytes("DEF\\n",4);
 assert(!strcmp(hes_output[2],"ABCDEF"));
 char longline[256];
 memset(longline,'X',sizeof(longline));
 hes_console_bytes(longline,sizeof(longline));
 assert(hes_col==22 && strlen(hes_output[2])==78);
 hes_abort_report(6,1,NULL,0,NULL,0);
 hes_abort_report(6,1,longline,sizeof(longline),"libA\\0libB",9);
 assert(!strcmp(hes_history[2],"0002 libA libB"));
 hes_spawn_row(0,"SPAWN 0 /USR/LIBEXEC/RC.TEMPORARYDATAVOLUME");
 hes_spawn_row(4,"FIRST SPAWN ERR 0");
 hes_spawn_row(5,"PID2 EXIT 0 SIG 0");
 hes_spawn_row(6,"GUARD ERR 2 /PATH");
 hes_spawn_row(7,"JOB OPEN 0");
 static uint32_t first[92][1440];
 assert(fb[2044][96]==0xffffff60U);
 memcpy(first,fb[2044],sizeof(first));
 hes_spawn_row(0,"SPAWN 0 /BIN/ECHO");
 hes_spawn_row(1,"TARGET 0 /BIN/ECHO");
 hes_spawn_row(2,"DYLD 0 /USR/LIB/DYLD");
 hes_spawn_row(3,"MACH LOAD 0");
 static uint32_t pinned[92][1440];
 memcpy(pinned,fb[1948],sizeof(pinned));
 assert(fb[1948][100]==0xffffff60U);
 hes_seq=1;
 hes_user_row(2,"NO CLOBBER");
 static uint32_t saved[92][1440];
 memcpy(saved,fb[1840],sizeof(saved));
 for(int i=0;i<18;i++)hes_early_line(0,"LATER STAGE");
 hes_early_line(0,"ROOT");
 assert(!strcmp(hes_history[0],"0020 ROOT"));
 assert(!strcmp(hes_history[1],"0011 LATER STAGE"));
 for(int x=96+16*9;x<1344;x++)for(int y=2164;y<2184;y++)assert(fb[y][x]==0xff101020U);
 assert(!memcmp(first,fb[2044],sizeof(first)));
 hes_fault_rows("fault", 0x1234, 0x5678, 0x9abc, 0xdef0, 1);
 static uint32_t fault[68][1440];
 memcpy(fault, fb[2044], sizeof(fault));
 hes_fault_rows("nested",0,0,0,0,0);
 hes_early_line(1,"fault");
 assert(!memcmp(fault, fb[2044], sizeof(fault)));
 assert(fb[2068][96]==0xff90ff90U && fb[2092][96]==0xff90ff90U);
 hes_user_row(2,"AFTER PANIC");
 hes_console_bytes("AFTER PANIC",11);
 assert(!memcmp(saved,fb[1840],sizeof(saved)));
 hes_registers("PC ESR FAR",1,2,3);
 static uint32_t snapshot[20][1440];
 memcpy(snapshot,fb[2234],sizeof(snapshot));
 hes_registers("CALLER REASON FLAGS",4,5,6);
 assert(!memcmp(snapshot,fb[2234],sizeof(snapshot)));
 hes_early_line(0,"must not overwrite");
 assert(hes_seq==20);
 for(int y=0;y<2304;y++)for(int x=0;x<1440;x++){
  int visible=((y>=1840&&y<1932&&(y-1840)%24<20)||(y>=1948&&y<2184&&(y-1948)%24<20)||(y>=2190&&y<2254&&(y-2190)%22<20))&&x>=96&&x<1344;
  assert((fb[y][x]!=0)==visible);
 }
 hes_panic_rows("FIRST PANIC");
 assert(!memcmp(pinned,fb[1948],sizeof(pinned)));
 assert(fb[1840][96]==0xffff9040U);
 char panic[391];
 memset(panic,'F',390);
 panic[390]=0;
 hes_panic_rows(panic);
 for(int i=0;i<4;i++) assert(fb[1840+i*24][96]==0xffff9040U);
 assert(!memcmp(pinned,fb[1948],sizeof(pinned)));
 assert(fb[1936][96]==0);
 hes_spawn_visible=0;
 hes_panic_rows("FIRST PANIC");
 assert(fb[1948][96]==0xffff9040U);
 hes_reset_status("D49 FASTBOOT IN 10 S");
 assert(fb[2260][96]==0xff60ffffU);
 assert(fb[2280][96]==0 && fb[2259][96]==0 && fb[2279][1344]==0);
 puts("history, freeze, register retention, bounds OK");
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/check','-'],input=code,text=True,check=True)
 subprocess.run([d+'/check'],check=True)

# Exercise the actual label updates with one synthetic tick per second.
start = s.index('char label[] = "D49 FASTBOOT')
timer = s[start:s.index('if (!hes_restart_reason)', start)]
import re
timer, count = re.subn(r'__asm__ volatile\(.*?\);', lambda m:
    'freq = 1;' if 'cntfrq' in m[0] else 'start = 0;' if 'dsb' in m[0] else 'now++;',
    timer, flags=re.S)
assert count == 3
check = '''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned now;
static void hes_reset_status(const char *label) {
    char expected[40];
    snprintf(expected, sizeof expected, "D49 FASTBOOT IN %02u S", 10-now);
    assert(now < 10 && !strcmp(label, expected));
    puts(label);
}
static void countdown(void) {
    uint64_t freq, start;
''' + timer + '''
}
int main(void) { countdown(); assert(now == 10); }
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/timer','-'],input=check,text=True,check=True)
    output = subprocess.check_output([d+'/timer'],text=True,timeout=3)
    assert output.splitlines() == [f'D49 FASTBOOT IN {i:02} S' for i in range(10,0,-1)]
    print('D49 countdown labels 10 through 01 OK')
