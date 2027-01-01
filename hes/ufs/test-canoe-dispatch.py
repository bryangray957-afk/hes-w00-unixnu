"""Drive the actual two-request dispatcher from four contending reader threads."""
import os
from pathlib import Path
import subprocess,tempfile
here=Path(__file__).resolve().parent
code=r'''
#include "canoe_mcq.h"
#include <mutex>
#include <condition_variable>
#include <thread>
#include <cassert>
#include <chrono>
#include <cstdio>
using namespace std;
#ifdef HES_LOGIN_DIRECT
uint64_t hes_first_event[5],testNow=1000;
unsigned hes_dock_snapshot[7],phaseEvents=0;
#ifdef HES_STAGE_TOUCH
struct HesPerfWorker {
    struct {uint64_t until=0;} lastInput;
    static uint64_t millis(uint64_t t){return t;}
} hesPerf;
unsigned touchReports=0;
#ifdef HES_STAGE_STREAM
unsigned pairReports=0;
#endif
#endif
uint64_t mach_absolute_time(){return testNow;}
unsigned hesBootMs(){return unsigned(testNow);}
void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *end){
    assert(scale==1000000);*end=testNow+ms;
}
void hes_record(const char *msg){
    unsigned ms,mode,count;
#ifdef HES_STAGE_STREAM
    if(sscanf(msg,"MARK STAGEPAIR tries=%u accepted=%u pages=%u",&ms,&mode,&count)==3){
        assert(ms && mode<=ms && count==mode*56);
        ++pairReports;
    }
#endif
#ifdef HES_STAGE_TOUCH
    if(sscanf(msg,"MARK STAGEUI tries=%u accepted=%u pages=%u",&ms,&mode,&count)==3){
        assert(ms && mode<=ms && count>=mode*15 && count<=mode*28);
        ++touchReports;
    }
#endif
    if(sscanf(msg,"MARK LOGINIO ms=%u mode=%u bypass=%u",&ms,&mode,&count)==3){
        assert(ms==testNow);
        if(!phaseEvents)assert(mode==1 && !count);
        else assert(phaseEvents==1 && mode==(hes_dock_snapshot[0]?2u:3u) && count==2);
        ++phaseEvents;
    }
}
#else
void hes_record(const char *msg){assert(msg && *msg);}
#endif
struct IOLock {mutex lock;condition_variable cv;};
IOLock disk;
auto *diskLock=&disk;
IOLock *IOLockAlloc(){static IOLock g;return &g;}
void IOLockLock(IOLock *l){l->lock.lock();}
void IOLockUnlock(IOLock *l){l->lock.unlock();}
void IOLockSleep(IOLock*l,void*,int){
    unique_lock<mutex> guard(l->lock,adopt_lock);
    l->cv.wait(guard);guard.release();
}
static unsigned wakeCalls;
void IOLockWakeup(IOLock*l,void*,bool){__atomic_add_fetch(&wakeCalls,1u,__ATOMIC_RELAXED);l->cv.notify_all();}
using thread_call_param_t=void*;
using thread_call_t=void(*)(void*,void*);
constexpr int THREAD_UNINT=0,THREAD_CALL_PRIORITY_KERNEL_HIGH=4;
unsigned hesTableReads,readLimit=14,storageFail,hesShortPolls,hesSleepPolls,hesReadOps,hesWorstTicks,storageReads,storageLast;
uint64_t hesBusyTicks,hesRouteTicks,hesLockTicks;
uint64_t hesDeviceClock(){return chrono::steady_clock::now().time_since_epoch().count();}
void *ctx;
unsigned starts;
thread_call_t thread_call_allocate_with_priority(thread_call_t cb,void *p,int){ctx=p;return cb;}
void thread_call_enter(thread_call_t){++starts;}
alignas(4096) unsigned char dataArea[524288];
struct {
    uint64_t routeTicks;
    bool rootRead;
    unsigned shorts,sleeps;
    uintptr_t buf=uintptr_t(dataArea);
} diskIO;
struct {
    hesufs::CanoeMcq engine;
    void start(){engine.active=true;}
    void publish(){}
    template<class Feed> bool stream(Feed &feed){
        assert(diskIO.rootRead);
        unsigned ids[4];
        for(auto &id:ids){
            hesufs::CanoePool::Job j;
            id=feed.pop(j);
            assert(id<4 && j.state==hesufs::CanoePool::Active);
            if(j.lba==57510700)return engine.fault(12);
            dataArea[hesufs::CanoePool::offset(id)]=j.lba&255;
        }
        engine.peak=4;engine.pairs+=2;
        for(int i=3;i>=0;--i){
            feed.ready(ids[i]);
            // A reader must be able to consume its data before the next CQE.
            for(;;){
                lock_guard<mutex> g(feed.gate->lock);
                if(feed.pool.job[ids[i]].state==hesufs::CanoePool::Free)break;
            }
        }
        return true;
    }
} canoeIO;
''' + (here.parent/'display/canoe_dispatch.inc').read_text() + r'''
int main(){
    auto &s=dispatchIO;
    s.start();
#ifdef HES_STAGE_MEDIUM
#ifdef HES_LOGIN_DIRECT
    unsigned early=hesWideMedium(57510656,8);
    assert(early<16 && !phaseEvents);
    hes_first_event[3]=1;
    assert(hesWideMedium(57510664,8)==s.pool.slots);
    testNow+=34999;
    assert(hesWideMedium(57510664,8)==s.pool.slots && phaseEvents==1);
    assert(s.pool.take()==early && !s.pool.n && !s.exhausted);
    s.pool.finish(early,s.pool.slots,true);hesWideRelease(early);
#ifdef TEST_EXPIRE
    ++testNow;
#else
    hes_dock_snapshot[0]=77;
#endif
    unsigned late=hesWideMedium(57510664,8);
    assert(late<16 && phaseEvents==2 && s.pool.take()==late);
    s.pool.finish(late,s.pool.slots,true);hesWideRelease(late);
    s.running=false;starts=0;
    hes_dock_snapshot[0]=0;
    puts("Login phase: outstanding loan retained, direct fallback, one-way resume OK");
#endif
    for(unsigned pages=5;pages<=14;pages++){
        auto &p=s.pool;
        unsigned cap=pages<=7?8:4;
        for(unsigned i=0;i<cap;i++){
            unsigned id=hesWideMedium(57510656+pages*i,pages);
            assert(id<p.staged && p.job[id].pages==pages);
            for(unsigned j=0;j<p.staged;j++)if(id!=j && p.job[j].state!=p.Free){
                assert(p.offset(j)+4096*p.job[j].pages<=p.offset(id) ||
                       p.offset(id)+4096*pages<=p.offset(j));
            }
        }
        assert(hesWideMedium(57510656,pages)==p.slots);
        assert(p.submit(57510800,28)<p.staged && p.submit(57510828,28)<p.staged);
        while(p.n){unsigned id=p.take();p.finish(id,p.slots,true);hesWideRelease(id);}
        s.running=false;starts=0;
    }
    assert(hesWideMedium(57510656,4)==s.pool.slots);
    assert(hesWideMedium(57510656,15)==s.pool.slots);
    assert(hesWideMedium(57510656+510,8)==s.pool.slots);
#ifdef HES_STAGE_TOUCH
    {
        auto &p=s.pool;
        auto &input=hesPerf.lastInput.until;
        const auto no=p.slots;
        input=testNow;
        assert(hesWideMedium(57510656,15)==no); // Touch before Dock.
        hes_dock_snapshot[0]=77;
        for(auto t:{uint64_t(0),testNow+1,testNow-6000}){
            input=t;
            assert(hesWideMedium(57510656,28)==no && !p.n);
        }
        assert(!touchReports);
        input=testNow-5999;
        assert(hesWideMedium(57510656,29)==no);
        assert(hesWideMedium(57510656+498,15)==no);
        for(unsigned pages=15;pages<=28;pages++){
            const unsigned first=57510656+512-pages;
            auto a=hesWideMedium(first,pages);
            assert(a<4 && p.n==1 && p.job[a].pages==pages);
            assert(hesWideMedium(first,pages)==no && p.n==1); // Demand queued.
            assert(p.take()==a);
            auto b=hesWideMedium(first,pages);
            assert(b<4 && b!=a && p.take()==b);
            assert(hesWideMedium(first,pages)==no && !p.n); // Keep two extents.
            auto c=p.submit(57510656,28),d=p.submit(57510684,28);
            assert(c<4 && d<4 && p.take()==c && p.take()==d);
            ++testNow;
            for(auto id:{d,c,b,a}){p.finish(id,no,true);hesWideRelease(id);}
            assert(hesWideMedium(first,pages)==no && !p.n);
            input=testNow-5999;
        }
        assert(touchReports>=5 && !s.exhausted);
        // A partial slot is still pinned. Do not overlap its free prefix.
        auto tail=hesWideMedium(57510656,5);
        assert(tail>=4 && tail<16 && p.take()==tail);
        auto large=hesWideMedium(57510661,16);
        assert(large<4 && large!=tail%4 && p.take()==large);
        assert(hesWideMedium(57510677,16)==no);
        for(auto id:{large,tail}){p.finish(id,no,true);hesWideRelease(id);}
#ifdef HES_STAGE_STREAM
        input=0;
        for(unsigned first:{57510656u,61049088u,61761280u}){
            unsigned other=0;
            hes_dock_snapshot[0]=0;
            assert(hesWideStreamPair(first,28,&other)==no && other==no && !p.n);
            hes_dock_snapshot[0]=77;
            assert(hesWideStreamPair(first,28,nullptr)==no && !p.n);
            assert(hesWideStreamPair(first,27,&other)==no && other==no);
            assert(hesWideStreamPair(first+457,28,&other)==no && !p.n);
            unsigned part=p.stageMedium(first+63,5);
            assert(part<p.staged && p.n==1);
            assert(hesWideStreamPair(first,28,&other)==no && other==no && p.n==1);
            assert(p.take()==part);
            assert(hesWideStreamPair(first,28,&other)==no && other==no && !p.n);
            p.finish(part,no,true);hesWideRelease(part);
            auto queued=p.submit(first+80,28,0x110000000ull);
            assert(queued<p.slots && p.n==1);
            assert(hesWideStreamPair(first,28,&other)==no && other==no && p.n==1);
            assert(p.take()==queued);p.finish(queued,no,true);p.release(queued);
            auto a=hesWideStreamPair(first+456,28,&other);
            assert(a<4 && other<4 && a!=other && p.n==2);
            assert(p.take()==a && p.take()==other && p.job[other].lba==first+484);
            assert(p.job[a].pages==28 && p.job[other].pages==28);
            unsigned retry=3;
            assert(hesWideStreamPair(first,28,&retry)==no && retry==no && !p.n);
            auto c=p.submit(first,28),d=p.submit(first+28,28);
            assert(c<4 && d<4 && p.take()==c && p.take()==d);
            for(auto id:{other,c,a,d}){p.finish(id,no,true);hesWideRelease(id);}
        }
        assert(pairReports>=4 && !s.exhausted && !p.n);
        puts("Pair staging: three volumes, group edge, queued work, partial loans and two reserved extents OK");
#endif
        s.running=false;starts=0;
        puts("Touch staging: 15-28 pages, expiry, demand priority, tail isolation and two extents reserved OK");
    }
#endif
    assert(!s.exhausted && !s.pool.n);
#endif
    // No speculative admission while demand is queued, or if it would
    // leave fewer than two free slots. No foreground exhaustion charge.
    for(unsigned start:{57510656u,61049088u,61761280u}){
        assert(s.pool.sameGroup(start+228,56) && s.pool.sameGroup(start+456,56));
        assert(!s.pool.sameGroup(start+457,56) && !s.pool.sameGroup(start+511,2));
    }
    unsigned a=s.pool.submit(57510656,1);
    assert(hesWideSpare(57510657,28)==s.pool.slots && s.pool.n==1 && s.pool.take()==a);
    unsigned b=s.pool.submit(57510658,1);
    assert(s.pool.take()==b && hesWideSpare(57510659,28)==s.pool.slots);
    s.pool.finish(a,b,true);
    assert(hesWideSpare(57510659,28)==s.pool.slots);
    s.pool.release(a);
    unsigned spec=hesWideSpare(57510659,28);
    assert(spec<4 && s.pool.take()==spec && !s.exhausted);
    s.ready(spec);
    assert(!wakeCalls && hesWideWait(spec));
    storageReads=0;s.pool.release(spec);s.pool.release(b);
    assert(starts==1);s.running=false;starts=0;
    puts("Speculative admission yields to queued reads and reserves two slots OK");
    constexpr uint64_t lo=0x110000000ull,hi=lo+0x54000;
    for(unsigned early=0;early<=1;early++)for(unsigned reverse=0;reverse<=1;reverse++){
        s.pool.clientSlots=1;
        auto a1=reverse?hi:lo,a2=reverse?lo:hi;
        auto send=[&](unsigned lba,unsigned pages){
            return hesQueueRead(lba,pages,false,nullptr,a1,nullptr,a2);
        };
        assert(send(57510656+457,56)==s.pool.slots && send(57510656,27)==s.pool.slots);
        assert(send(57510656,28)==s.pool.slots && send(57510656,57)==s.pool.slots);
        assert(!s.pool.n && !starts);
        unsigned id=send(57510656+456,56);
        assert(starts==1 && id==0 && s.pool.n==1);
        assert(send(57510656,56)==s.pool.slots && s.pool.n==1);
        assert(s.take()==id && !s.pool.n);
        auto &job=s.pool.job[id];
        assert(job.client==a1 && job.client2==a2 && job.extra==28 && job.second==s.pool.slots);
        if(early)s.ready(id);
        thread reader([&]{assert(hesWaitSlot(id,true));});
        if(!early){
            for(;;){
                lock_guard<mutex> g(s.gate->lock);
                if(s.sleeping[id])break;
            }
            assert(!wakeCalls);s.ready(id);
        }
        reader.join();
        assert(storageReads==56 && wakeCalls==unsigned(!early) && !s.sleeping[id]);
        hesWideRelease(id);assert(job.state==s.pool.Free);
        // Reuse the same command tag with a short request and no stale PRD.
        assert(hesQueueRead(57510656,1,false,nullptr,lo)==id && s.take()==id);
        assert(!job.client2 && !job.extra && job.second==s.pool.slots);
        s.ready(id);assert(hesWaitSlot(id,true));hesWideRelease(id);
        s.running=false;starts=wakeCalls=storageReads=s.exhausted=0;
    }
    s.pool.clientSlots=s.pool.staged;
    unsigned one=hesQueueRead(57510656,56,false,nullptr,lo,nullptr,hi);
    assert(s.take()==one && !s.pool.n);
    thread reader([&]{assert(!hesWaitSlot(one,true));});
    for(;;){
        lock_guard<mutex> g(s.gate->lock);
        if(s.sleeping[one])break;
    }
    {
        lock_guard<mutex> g(s.gate->lock);
        s.pool.finish(0,s.pool.slots,false);
        for(auto &job:s.pool.job)IOLockWakeup(s.gate,&job,false);
    }
    reader.join();
    assert(!s.sleeping[one] && s.pool.failed && s.pool.job[one].state==s.pool.Poison);
    s.pool={};wakeCalls=0;
    s.running=false;starts=storageReads=0;
    puts("Two direct PRDs, one tag and wake, early CQE, boundary, reuse and failure OK");
    for(int round=0;round<2;round++){
        thread readers[4];
        for(unsigned k=0;k<4;k++)readers[k]=thread([&,k]{
            unsigned id=~0u;
            unsigned lba=(round?57510700u:57510656u)+k*(1-round);
            auto *data=hesWideRead(lba,28,&id);
            if(round){assert(!data);return;}
            assert(data && *data==(lba&255));
            hesWideRelease(id);
        });
        for(;;){
            lock_guard<mutex> g(s.gate->lock);
            if(s.pool.n==4)break;
        }
        unsigned id=~0u;
        assert(!hesWideRead(57510656,1,&id));
        s.worker(ctx,nullptr);
        for(auto &r:readers)r.join();
        assert(!s.running);
        for(auto asleep:s.sleeping)assert(!asleep);
    }
    assert(starts==2 && storageReads==112 && s.issued==1 && s.stats==1024 && s.paired==2);
    assert(s.pool.failed && storageFail && s.exhausted==2);
    puts("Four concurrent clients, two pairs, saturation and fault wakeups OK");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    for flags in ([],['-DHES_STAGE_MEDIUM'],['-DHES_STAGE_MEDIUM','-DHES_LOGIN_DIRECT'],
                  ['-DHES_STAGE_MEDIUM','-DHES_LOGIN_DIRECT','-DTEST_EXPIRE'],
                  ['-DHES_STAGE_MEDIUM','-DHES_LOGIN_DIRECT','-DHES_STAGE_TOUCH'],
                  ['-DHES_STAGE_MEDIUM','-DHES_LOGIN_DIRECT','-DHES_STAGE_TOUCH','-DHES_STAGE_STREAM']):
        subprocess.run([os.environ.get('CXX','clang++'),*flags,'-std=c++17','-fsanitize=address,undefined','-pthread','-I',str(here),'-x','c++','-','-o',tmp+'/test'],input=code,text=True,check=True)
        subprocess.run([tmp+'/test'],timeout=10,check=True)
