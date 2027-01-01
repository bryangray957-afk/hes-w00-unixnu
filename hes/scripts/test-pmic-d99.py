"""Exercise the patched XNU worker with a bounded mock SPMI v8 controller."""
from pathlib import Path
import tempfile, subprocess, sys
root=Path(sys.argv[1]) if len(sys.argv)>1 else next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work'))
src=(root/'osfmk/arm/arm_init.c').read_text()
fn=src[src.index('static unsigned hes_pings'):src.index('static void\nhes_watchdog_sample')]
fn=fn.replace('__asm__ volatile("dsb sy" ::: "memory");','bus();').replace('__asm__ volatile("dmb sy" ::: "memory");','')
code=r'''
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef uintptr_t vm_offset_t;
static uint32_t mem[0xd00000/4];
#define REG(a) mem[((a)-0xc400000)/4]
#define OWNER REG(0xc42a000+4*609)
#define MAP REG(0xc403000+4*609)
static uint32_t *obs=&REG(0xc4c0000+32*609),*ch=&REG(0xc900000+512*609);
static unsigned mode,read_count,write_count,maps,index_reg,drops,write_status;
static unsigned fault_after,fault_reg,fault_left,collision;
static uintptr_t ml_io_map(uintptr_t pa,uintptr_t size){
 assert(pa>=0xc400000 && pa<0xcd00000 && !(pa&4095) && size==4096);
 maps++;
 return mode==1?0:(uintptr_t)&REG(pa);
}
static void bus(void){
 if(obs[0]){
  unsigned off[]={0x46,0x4a,0x4b,0x50,0x47},data[]={0x80,0x4c,0x1d,7,0};
  unsigned i=index_reg;read_count++;index_reg=(index_reg+1)%5;
  assert(obs[0]==((1u<<27)|(off[i]<<4)));
  obs[0]=0;obs[2]=mode==4?5:mode==5?0:1;obs[6]=data[i]^(mode==6);
  if(drops && i==3){drops--;obs[2]=9;index_reg=0;}
  if(mode==11 && i==3)obs[2]=13;
  if(mode==7 && i==4)OWNER=1;
  if(fault_left && write_count==fault_after && i==fault_reg){
   --fault_left;obs[6]^=0x80;index_reg=0;
  }
 }else if(ch[0]){
  assert(ch[0]==0x470 && ch[4]==0x80 && !OWNER && MAP==0x15);
  write_count++;ch[0]=0;ch[2]=write_status?write_status:mode==8?5:mode==9?0:1;
 }
}
''' + fn
health='hes_timer_health(void)' in fn
if health:
 observer='hes_try_spmi(void)' in fn
 worker=(root/'iokit/bsddev/IOKitBSDInit.cpp').read_text()
 worker=worker[worker.index('static void\nhes_timer_thread'):worker.index('extern "C" void hes_early_line')]
 code+=r'''
typedef int wait_result_t;
static uint64_t ticks;
static unsigned naps,pauses,limit,late,stopped,lines;
static char loglines[32][96];
static void clock_get_uptime(uint64_t *n){*n=ticks;}
static void absolutetime_to_nanoseconds(uint64_t n,uint64_t *ns){*ns=n;}
static void hes_record(const char *s){
 assert(lines<32 && strlen(s)<95);strcpy(loglines[lines++],s);
}
static void IOSleep(unsigned ms){
 assert(ms==250 || ms==10000);
 ticks+=ms*1000000ULL;
 if(ms==250){
  ++pauses;
#ifdef HES_OBSERVER_TEST
  if(collision){hes_leave_spmi();collision=0;}
#endif
  if(mode==10)OWNER=1;
 }else{
  if(++naps==limit)OWNER=1;
  if(naps==late)ticks+=15000000000ULL;
 }
 assert(naps+pauses<=90);
}
static int current_thread(){return 1;}
static void thread_terminate(int t){assert(t==1);stopped++;}
''' + worker + r'''
static void run(unsigned state,unsigned lost,unsigned wr,unsigned successes,unsigned delay,unsigned owner_at=0){
 mode=state;drops=lost;write_status=wr;limit=owner_at?owner_at:successes;late=delay;OWNER=0;MAP=0x15;
 hes_pings=lines=naps=pauses=stopped=index_reg=read_count=write_count=0;ticks=1;
 hes_timer_thread(NULL,0);
 assert(stopped==1 && hes_pings==successes && naps==successes && lines>0);
 assert(hes_timer_health()==((uint64_t)hes_result<<32 | successes));
}
static void scenarios(){
 run(0,0,0,6,0);
 assert(read_count==30 && write_count==6 && !pauses && lines==3);
 assert(!strcmp(loglines[0],"MARK PMIC n=1 rc=0 retry=0 peak_ms=0"));
 assert(!strcmp(loglines[1],"MARK PMIC n=6 rc=0 retry=0 peak_ms=10000"));
 assert(!strcmp(loglines[2],"MARK PMIC n=6 rc=3 retry=0 peak_ms=10000"));
 run(0,0,0,3,1);assert(strstr(loglines[1],"n=2 rc=0 retry=0 peak_ms=25000"));
 for(unsigned i=1;i<=2;i++){
  run(0,i,0,1,0);
  assert(read_count==4*i+5 && write_count==1 && pauses==i && lines==i+2);
  assert(strstr(loglines[0],"n=0 rc=4361 retry=0"));
  assert(strstr(loglines[i],i==1?"rc=0 retry=1":"rc=0 retry=2"));
 }
 run(0,3,0,0,0);assert(hes_result==0x1109 && read_count==12 && pauses==2 && !write_count);
 run(10,1,0,0,0);assert(hes_result==3 && read_count==4 && pauses==1 && !write_count);
 unsigned bad[]={4,5,6,7,11};
 for(unsigned m:bad){run(m,0,0,0,0);assert(!write_count && !pauses);}
 unsigned errors[]={3,5,9,13};
 for(unsigned e:errors){run(0,0,e,0,0);assert(write_count==1 && !pauses);}
 run(9,0,0,0,0);assert(hes_result==0x200 && write_count==1 && !pauses);
#ifdef HES_OBSERVER_TEST
 assert(hes_try_spmi() && !hes_try_spmi());collision=1;
 run(0,0,0,1,0);assert(pauses==1 && read_count==5 && write_count==1 && !hes_spmi_busy);
 for(unsigned i=0;i<5;i++){
  fault_reg=i;fault_after=i==4?74:53;
  const bool observed=i==0||i==4;
  fault_left=1;
  run(0,0,0,fault_after+(observed?1:0),0,fault_after+1);
  assert(!hes_spmi_busy && !fault_left && write_count==fault_after+(observed?1:0));
  assert(read_count==write_count*5+i+1 && pauses==unsigned(observed));
  if(!observed)continue;
  assert(strstr(loglines[lines-3],i?"reg=71 value=128 n=74":"reg=70 value=0 n=53"));
  assert(strstr(loglines[lines-2],"rc=0 retry=1"));
  // Terminal after two retries. No write until all five reads match.
  fault_after=1;fault_left=3;run(0,0,0,1,0,2);
  assert(!fault_left && pauses==2 && write_count==1 && read_count==5+3*(i+1));
  fault_left=1;run(10,0,0,1,0,2);
  assert(hes_result==3 && read_count==5+i+1 && write_count==1 && pauses==1);
  fault_after=0;fault_left=1;run(0,0,0,0,0);
  assert(!write_count && !pauses && !hes_spmi_busy);
 }
#endif
}
'''
 if observer: code='#define HES_OBSERVER_TEST 1\n'+code
code+=r'''
int main(void){
 REG(0xc400000)=0x80000001;REG(0xc400004)=610;MAP=0x15;
 mode=1;assert(!hes_service_inherited_timer());mode=0;
 for(int i=0;i<16;i++)assert(hes_service_inherited_timer());
 assert(hes_pings==16 && write_count==16 && maps==10);
 for(mode=2;mode<=9;mode++){
  index_reg=read_count=0;OWNER=mode==2;MAP=mode==3?0x115:0x15;
  assert(!hes_service_inherited_timer() && hes_result && hes_pings==16);
  assert(write_count==(mode<=7?16:mode+9));
 }
''' + (' scenarios();' if health else '') + r'''
}
'''
with tempfile.TemporaryDirectory() as d:
 b=Path(d)/'test'
 subprocess.run(['c++','-std=c++17','-Wall','-Werror','-x','c++','-','-o',b],input=code,text=True,check=True)
 subprocess.run([b],check=True,timeout=5)
print('D99 mapping, 16 successful transactions, owner change, invalid signature, denied and timeout OK')
if health: print('PMIC timer: 6-ping cadence, delay, retry cap, revalidation and no replay of writes OK')
if health and observer: print('HES SPMI contention, 53/74 ping traces, persistent mismatch, owner change and first probe OK')
