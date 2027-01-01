from pathlib import Path
import subprocess,tempfile
s=next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/osfmk/arm/arm_init.c')).read_text()
fn=s[s.index('static unsigned hes_spawn_visible;'):s.index('void hes_user_row(unsigned slot')]
code=r'''
#include <string.h>
#include <stdio.h>
#include <assert.h>
static unsigned hes_trace_active=2,hes_busy,hes_frozen;
static char rows[8][79];
static void hes_draw(unsigned y,const char *s,unsigned ink) {
 assert(y>=1948 && y<=2116 && (y-1948)%24==0 && strlen(s)<=78 && ink);
 strcpy(rows[(y-1948)/24],s);
}
''' + fn + r'''
int main(void) {
 hes_spawn_row(0,"SPAWN");
 for(unsigned i=0;i<6;i++){
  char t[64]; snprintf(t,sizeof(t),"D61 FD1 D64 ROW %u",i);
  hes_spawn_row(8,t);
 }
 hes_spawn_row(8,"D60 ECHO PID");
 hes_spawn_row(0,"SPAWN");
 hes_spawn_row(9,"EXIT 0");
 for(unsigned i=0;i<5;i++)assert(rows[i][4]=='1'+i);
 assert(!strcmp(rows[5],"EXIT 0") && !hes_busy);
 hes_frozen=1;
 hes_spawn_row(8,"D61 FD1 D64 FROZEN");
 assert(!strcmp(rows[4],"ROW 5"));
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/check','-'],input=code,text=True,check=True)
 subprocess.run([d+'/check'],check=True)
print('D64 five-row scroll, exit, freeze and retention OK')
