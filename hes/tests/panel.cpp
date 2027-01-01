#include <cstdio>
#include <cstring>
#include <cassert>
#include "HesDpuPolicy.h"
using namespace hesdpu;
static unsigned hes_diag_contacts,latchedFrames,hes_ws_submit_ok,hes_ws_submit_fail,hes_diag_touch[5];
void absolutetime_to_nanoseconds(uint64_t n,uint64_t *out){*out=n;}
using wait_result_t=int;
void IOSleep(unsigned){}
uint64_t mach_absolute_time(){static uint64_t now;return now+=1000000;}
#include "HesTelemetry.h"
unsigned hes_ws_activity[7];
unsigned hes_usb_state(){return ~0u;}
void hes_prime_stats(unsigned *v){v[0]=2668800;v[1]=4500000;}
unsigned hes_rank_scan(void *v){
 static unsigned n; ++n;
 auto &b=*static_cast<HesRank::Buffer *>(v);
 b.used=4;
 b.items[0]={1,500000ULL*n,"low"};
 b.items[1]={2,2000000ULL*n,"WindowServer"};
 b.items[2]={3,1000000ULL*n,"kernel_task"};
 b.items[3]={4+n,8000000ULL*n,"new"};
 return 4;
}
unsigned hes_preempt_slow;
void hes_panel_cpu(unsigned *p){
 unsigned a[]={0x40000,0,1,2496000,1747200,3,598,latchedFrames*4,4,63,72};
 memcpy(p,a,sizeof a);
}
unsigned hes_panel_gpu(){return 11|(5<<8);}
void hes_wait_stats(unsigned *p){p[0]=latchedFrames*500;p[1]=0;}
static unsigned pixels[W*H];
int main(){
 (void)rankWorker;
 ranking.scan();ranking.scan();
 auto &rows=ranking.rows[ranking.shown];
 assert(strstr(rows.line[0],"200 %  WINDOWSERVER"));
 assert(strstr(rows.line[1],"100 %  KERNEL-TASK"));
 assert(strstr(rows.line[2],"50 %  LOW"));
 for(unsigned i=1;i<=66;i++){
    hes_ws_activity[0]+=5;hes_ws_activity[1]+=4;hes_ws_activity[2]+=3;
    hes_ws_activity[3]+=2;hes_ws_activity[4]++;
    hes_diag_contacts+=23;hes_diag_touch[3]+=2;
    latchedFrames+=i<62?30:12;hes_ws_submit_ok+=45;hes_diag_touch[2]+=21;
    hesPanel.tick(i*1000000000ULL);
 }
 auto &l=hesPanel.images[hesPanel.shown].lines;
 assert(strstr(l[0],"USB FFFFFFFF"));
 assert(strstr(l[4],"WS IN 5 LOCK 4 OUT 3"));
 assert(strstr(l[5],"FENCE 2/1 GOP 0/0"));
 assert(strstr(l[6],"RAW 23 HID 21 UP 2"));
 assert(strstr(l[7],"SEL 2668 CAP 4500 GOT 1747"));
 hesPanel.draw(pixels,false);
 assert(hesPanel.count==60 && !hesPanel.reader);
 printf("P5\n1440 331\n255\n");
 for(unsigned n=(H-430)*W;n<(H-99)*W;n++)putchar(pixels[n]&255);
}
