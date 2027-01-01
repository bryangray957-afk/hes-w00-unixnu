// Replay both CoreTime and clock.c callers against the actual sysctl handlers.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HES_CORETIME_TEST 1
#define HES_DAILY_BUILD_UTC 1798449000ULL
static int (*read_utc)(uint64_t *);
static void (*set_utc)(uint64_t);
void armdt_platform_clock_register(int (*reader)(uint64_t *),void (*setter)(uint64_t)){
    assert(!read_utc && !set_utc);
    read_utc=reader;
    set_utc=setter;
}
#define FALSE 0
typedef bool boolean_t;
typedef uint64_t clock_sec_t;
typedef uint32_t clock_usec_t;
static bool irq, entitled, fail_in, fail_out;
static uint64_t ticks = 19200000u * 6u + 19;
static bool ml_set_interrupts_enabled(bool v) {bool was=irq;irq=v;return was;}
static uint64_t mach_absolute_time(void){assert(!irq);return ticks-121;}
static uint64_t ml_get_hwclock(void){assert(!irq);return ticks;}
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *v){*v=t*625/12;}
static void clock_get_calendar_microtime(clock_sec_t *s,clock_usec_t *u){*s=1800000000;*u=123456;}
static bool IOCurrentTaskHasEntitlement(const char *key){
    assert(!strcmp(key,"com.apple.private.settime"));
    return entitled;
}
struct Request {void *oldptr;size_t oldlen;void *newptr;size_t newlen;size_t used;};
static int out(struct Request *r,void *p,size_t n){
    if(fail_out)return EFAULT;
    if(r->oldptr && r->oldlen<n)return ENOMEM;
    if(r->oldptr)memcpy(r->oldptr,p,n);
    r->used=n;
    return 0;
}
static int in(struct Request *r,void *p,size_t n){
    if(fail_in)return EFAULT;
    assert(r->newptr && r->newlen==n);
    memcpy(p,r->newptr,n);return 0;
}
#define SYSCTL_HANDLER_ARGS (void *oidp,void *arg1,int arg2,struct Request *req)
#define SYSCTL_OUT out
#define SYSCTL_IN in
#define HES_STOCK_RTC 1
static unsigned rtc_attempts;
static uint64_t mockUtc;
unsigned hes_board_rtc(uint64_t floor,uint64_t *seconds){
    assert(floor==HES_DAILY_BUILD_UTC);
    ++rtc_attempts;
    if(!mockUtc)return 5;
    *seconds=mockUtc;
    return 1;
}
#include "../daily/HesCoreTime.c"
int main(void){
    uint64_t v[4];
    assert(read_utc && set_utc && !read_utc(v) && v[0]==HES_DAILY_BUILD_UTC+6);
    assert(rtc_attempts==1 && hes_rtc_status()==5 && !hes_rtc_gauge_utc());
    set_utc(1800000100);
    ticks+=19200000;
    assert(!read_utc(v) && v[0]==1800000101);
    set_utc(1);
    assert(!read_utc(v) && v[0]==1800000101);
    set_utc(1799999900);
    assert(!read_utc(v) && v[0]==1799999900);
    ticks-=19200000;
    struct Request r={0};
    assert(!hes_monotonic_read(NULL,NULL,1,&r) && r.used==8);
    assert(!hes_monotonic_read(NULL,NULL,0,&r) && r.used==4);
    for(unsigned n=0;n<=sizeof v;n++){
        for(unsigned state=0;state<2;state++){
            irq=state;
            memset(v,0xff,sizeof v);
            r=(struct Request){v,n,NULL,0,0};
            int err=hes_monotonic_read(NULL,NULL,1,&r);
            if(n<8 || (n>8 && n<16)){
                assert(err==ENOMEM && !r.used && v[0]==UINT64_MAX && v[1]==UINT64_MAX);
            }else{
                assert(!err && r.used==(n==8?8:16) && v[0]==6000000);
                assert(v[1]==(n==8?UINT64_MAX:ticks-121));
            }
            assert(v[2]==UINT64_MAX && v[3]==UINT64_MAX && irq==state);
        }
    }
    r=(struct Request){v,4,NULL,0,0};
    assert(!hes_monotonic_read(NULL,NULL,0,&r) && (uint32_t)v[0]==6 && r.used==4);
    ++ticks;r.oldlen=8;
    assert(!hes_monotonic_read(NULL,NULL,1,&r) && v[0]==6000001);
    assert(!hes_clock_offset(NULL,NULL,0,&r) && v[0]==1800000000123456ull-6000001);
    uint64_t initial=v[0];
    int64_t correction=-5067;
    r.newptr=&correction;r.newlen=8;
    assert(hes_clock_offset(NULL,NULL,0,&r)==EPERM);
    entitled=true;
    r.newlen=4;assert(hes_clock_offset(NULL,NULL,0,&r)==EINVAL);
    r.newlen=8;fail_out=true;assert(hes_clock_offset(NULL,NULL,0,&r)==EFAULT);
    fail_out=false;fail_in=true;assert(hes_clock_offset(NULL,NULL,0,&r)==EFAULT);
    fail_in=false;
    assert(!hes_clock_offset(NULL,NULL,0,&r) && v[0]==initial);
    r.newptr=NULL;entitled=false;
    assert(!hes_clock_offset(NULL,NULL,0,&r) && (int64_t)v[0]==correction);
    assert(rtc_attempts==1 && !hes_rtc_gauge_utc());
    hes_tried=0;hes_calendar_base=HES_DAILY_BUILD_UTC;
    mockUtc=HES_DAILY_BUILD_UTC+5;
    assert(!read_utc(v) && v[0]==HES_DAILY_BUILD_UTC+6 && hes_rtc_status()==12 && !hes_rtc_gauge_utc());
    hes_tried=0;mockUtc=1800000000;
    assert(!read_utc(v) && v[0]==mockUtc && hes_rtc_status()==1);
    assert(hes_rtc_gauge_utc()==mockUtc && rtc_attempts==3);
    ticks+=19200000*2;
    assert(hes_rtc_gauge_utc()==mockUtc);
    ticks+=19200000;
    assert(!hes_rtc_gauge_utc() && !read_utc(v) && v[0]==mockUtc+3);
    set_utc(1800000111);
    assert(!read_utc(v) && v[0]==1800000111 && rtc_attempts==3);
    puts("HES CoreTime 66 length and IRQ checks, UTC offset, entitlement and copy faults OK");
}
