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
int main(void){
 hes_trace_base=(uintptr_t)fb+0xc00000UL;
 hes_trace_active=1;
 hes_early_line(0,"D9 06 ML PARSE CPU TOPOLOGY");
 hes_early_line(1,"panic: %s");
 hes_early_line(2,"abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz");
 for(int x=96+16*27;x<1344;x++) for(int y=2190;y<2210;y++) assert(fb[y][x]==0xff101020U);
 hes_trace_end();
 hes_trace_base=0;
 hes_early_line(0,"");
 for(int y=0;y<2304;y++)for(int x=0;x<1440;x++){
  int visible=y>=2190 && y<2254 && (y-2190)%22<20 && x>=96 && x<1344;
  assert((fb[y][x]!=0)==visible);
  if(visible)assert(0xfc800000UL+y*5760+x*4>=0xfd400000UL);
 }
 for(int y=2190;y<2210;y+=4){
  for(int x=96;x<304;x+=4)putchar(fb[y][x]==0xff60ffffU?'#':' ');
  puts("");
 }
 assert(fb[2190][96]==0xff60ffffU);
}
'''
with tempfile.TemporaryDirectory() as d:
 subprocess.run(['clang','-x','c','-Wall','-Werror','-o',d+'/check','-'],input=code,text=True,check=True)
 subprocess.run([d+'/check'],check=True)
