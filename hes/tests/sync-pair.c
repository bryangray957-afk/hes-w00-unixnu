/* Compile the actual pairing routine with host scheduling and clock stubs. */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { void *cpu_cache_dispatch; } cpu_data_t;
typedef void *thread_call_param_t;
typedef void (*callback_t)(void *,void *);
typedef struct mock_call { callback_t fn; void *arg; } *thread_call_t;
enum { THREAD_CALL_PRIORITY_KERNEL=1, THREAD_CALL_OPTIONS_ONCE=1 };
static cpu_data_t cpu;
static cpu_data_t *getCpuDatap(void){return &cpu;}
static int interrupts=1,preempt=0;
static int ml_get_interrupts_enabled(void){return interrupts;}
static int get_preemption_level(void){return preempt;}
static uint64_t now=10000000;
static uint64_t mach_absolute_time(void){return now;}
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *n){*n=t*1000;}
uint64_t hes_sync_pair_sample;
unsigned hes_panel_dark;
static int mode, queued, entered, joined, logs;
static pthread_t worker;
static const uintptr_t base=0x40000000;
static unsigned covered[102];
void hes_record(const char *s){
    assert(!strncmp(s,"MARK DPU SYNC2 ",15));
    ++logs;
}
static void FlushPoC_DcacheRegion(uintptr_t start,unsigned size){
    unsigned id=(unsigned)((start-base)/(256*1024));
    assert(id<102 && start==base+id*256*1024);
    assert(size==(id==101?64u*1024u:256u*1024u));
    assert(!__atomic_fetch_add(&covered[id],1u,__ATOMIC_RELAXED));
    if(!queued)now+=80;
    if(mode==3 && (id&1))sched_yield();
}
static thread_call_t thread_call_allocate_with_options(callback_t fn,void *arg,int pri,int flags){
    static struct mock_call mock;
    assert(pri==THREAD_CALL_PRIORITY_KERNEL && flags==THREAD_CALL_OPTIONS_ONCE);
    if(mode==4)return NULL;
    mock.fn=fn;mock.arg=arg;
    return &mock;
}
static void *run(void *arg){
    thread_call_t call=arg;
    call->fn(call->arg,NULL);
    return NULL;
}
static void thread_call_enter(thread_call_t call){
    assert(!queued);queued=1;++entered;
    if(mode==1)run(call);
    else if(mode==3)assert(!pthread_create(&worker,NULL,run,call));
}
static void thread_call_cancel_wait(thread_call_t call){
    assert(queued);++joined;
    if(mode==2)run(call);
    if(mode==3)assert(!pthread_join(worker,NULL));
    queued=0;now+=5000;
}

#include "pair-under-test.inc"

static void run_frame(int expect){
    memset(covered,0,sizeof(covered));
    hes_sync_pair_sample=now;
    int ok=hes_sync_pair(base);
    assert(!queued && entered==joined);
    if(expect>=0)assert(ok==expect);
    for(unsigned i=0;i<102;++i)assert(covered[i]==(unsigned)ok);
    now+=10000;
}
static void decision(void){
    for(unsigned cost=0;cost<=26000;cost+=100){
        struct hes_sync_trial t={0};
        assert(!hes_sync_select(&t,100));
        hes_sync_result(&t,cost,0);
        assert(hes_sync_select(&t,10000)==(cost>=4000 && cost<25000?0:-1));
    }
    for(unsigned cost=7199;cost<=7201;++cost){
        struct hes_sync_trial t={0};
        for(int i=1;i<=4;++i){
            assert(hes_sync_select(&t,i*16000)==(i>2));
            hes_sync_result(&t,i<=2?8000:cost,i<=2?0:51);
        }
        assert(hes_sync_select(&t,80000)==(cost<=7200?1:-1));
        assert(!hes_sync_select(&t,2000000));
    }
}
int main(int argc,char **argv){
    assert(argc==2);
    mode=atoi(argv[1]);
    decision();
    assert(!hes_sync_pair(base));
    hes_sync_pair_sample=now-120001;
    assert(!hes_sync_pair(base));
    interrupts=0;run_frame(0);interrupts=1;
    preempt=1;run_frame(0);preempt=0;
    hes_panel_dark=1;run_frame(0);hes_panel_dark=0;
    run_frame(1);run_frame(1);run_frame(1);
    if(mode==1){
        for(unsigned i=1;i<32;++i)run_frame(1);
        assert(entered==32);
        run_frame(1);run_frame(1);assert(entered==32);
    }else if(mode!=3){
        assert(entered==(mode==4?0:1));
        run_frame(0);
    }else{
        for(unsigned i=0;i<1024;++i){
            now+=1100000;
            run_frame(1);run_frame(1);run_frame(1);
        }
        assert(entered==1025);
    }
    assert(logs && entered==joined);
    printf("FP16 joined mode=%d enter=%d cancel/wait=%d OK\n",mode,entered,joined);
}
