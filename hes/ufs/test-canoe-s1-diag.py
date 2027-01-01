"""Replay the real S1 lock wrappers, F6/E0/D8 slots and contested returns."""
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

here=Path(__file__).resolve().parent
board=(here/'test-canoe-s1.cpp').read_text().split('int main()')[0]
source=(here.parent/'display/canoe_s1.inc').read_text()
timers=source[source.index('    uint64_t cost['):source.index('    IOBufferMemoryDescriptor *pinned')]
wrappers=source[source.index('    hesufs::CanoeIova::Result map('):source.index('};\nstatic HesUfsDomain')]
usb=(here.parent/'usb/cb3_243.h').read_text()
slots=usb[usb.index('                    }else if(!panicking && (delivered&127)==44){'):
          usb.index('                    }else if(!panicking && (delivered&127)==60){')]
read_hz='__asm__ volatile("mrs %0, cntfrq_el0":"=r"(hz));'
assert slots.count(read_hz)==2
code=board+r'''
constexpr uint64_t rate=19200000,ms=rate/1000;
struct Lock {bool held=false;uint64_t wait=0;} gate;
uint64_t now=0;
uint64_t hesDeviceClock(){
    uint64_t stamp=now;
    if(gate.held)now+=192; // 10 us between samples while holding the lock
    return stamp;
}
void IOLockLock(Lock *lock){assert(!lock->held);now+=lock->wait;lock->held=true;}
void IOLockUnlock(Lock *lock){assert(lock->held);lock->held=false;}
struct TestDomain : Board {
    CanoeS1 &s1=d;
    Lock *lock=&gate;
    bool attached(){return s1.phase()==s1.Live;}
''' + timers + wrappers + r'''
} hesUfsDomain;
void checkSlot(unsigned delivered,bool panicking,uint64_t frequency,const unsigned *expected=nullptr){
    unsigned hes_irq_slow=17;
    uint64_t hes_irq_peak=0x200000003ull;
    uint32_t live[10]={0xda000243,delivered,99,11,12,13,14,15,16,17};
    if(false){
''' + slots.replace(read_hz,'hz=frequency;') + r'''
    }
    assert(live[1]==delivered && live[2]==99);
    if(!panicking && (delivered&127)==44){
        assert(live[0]==0xf6000243 && live[3]==17 && live[4]==2 && live[5]==3);
        assert(live[7]==expected[2]);
        return;
    }
#ifdef HES_S1_DIAG
#ifdef HES_S1_PAIR_RELEASE
    if(!panicking && (delivered&127)==3){
        assert(live[0]==0xd8000243);
        for(unsigned j=0;j<7;j++)assert(live[3+j]==hesUfsDomain.revokes[j]);
        return;
    }
#endif
    if(!panicking && (delivered&127)==0 && expected){
        assert(live[0]==0xe0000243);
        for(unsigned j=0;j<7;j++)assert(live[3+j]==expected[j]);
        return;
    }
#endif
    // Invalid frequency/overflow must preserve all seven original DA fields.
    assert(live[0]==0xda000243);
    for(unsigned j=0;j<7;j++)assert(live[3+j]==11+j);
}
int main(){
    auto &s=hesUfsDomain;
    assert(s.prepare() && s.d.activate(s));
    CanoePool::Scatter sg{};
    CanoeS1::Mapping m{};
    assert(sg.append(0x234000000ull,s.base));
    auto drains=s.drains;
    gate.wait=3*ms;
    assert(s.map(sg,m,nullptr,nullptr)==CanoeIova::Mapped);
    assert(!gate.held && s.cost[1]==3*ms && s.walk(m.lease.bus)==sg.pa[0]);
    gate.wait=5*ms;
    assert(s.release(m,true,nullptr));
    assert(!gate.held && s.cost[1]==8*ms && s.drains==drains+1 && !s.d.used);
    unsigned expected[]={1,1,8,30,20,10,50};
    for(unsigned i=0;i<256;i++){
        checkSlot(i,false,rate,expected);
        checkSlot(i,true,rate,expected);
    }
#ifdef HES_S1_DIAG
    assert(s.cost[2]==13*192 && s.cost[3]==11*192);
    checkSlot(0,false,0);
    checkSlot(0,false,rate+(1ull<<32));
    // Historical wait already exceeded 32-bit microseconds after six minutes.
    s.cost[1]=5611823ull*ms+ms-1;
    expected[2]=5611823;
    checkSlot(128,false,rate,expected);
    checkSlot(172,false,rate,expected);
    s.diagCharge(CanoeS1::Sync,8,7);
    checkSlot(256,false,rate,expected);
    s.cost[1]=uint64_t(UINT32_MAX)*ms;
    expected[2]=UINT32_MAX;
    checkSlot(0,false,rate,expected);
    s.cost[1]+=ms;
    checkSlot(0,false,rate);
    s.cost[1]=8*ms;
    expected[2]=8;
    for(unsigned j=0;j<4;j++){
        auto ticks=s.phaseTicks[j];
        s.phaseTicks[j]=4295*rate;
        checkSlot(0,false,rate);
        s.phaseTicks[j]=UINT64_MAX;
        checkSlot(0,false,rate);
        s.phaseTicks[j]=ticks;
    }
    checkSlot(0,false,rate,expected);
    puts("S1 E0: lock wait in ms, four stages in us, long capture, panic and DA fallback OK");
#else
    assert(s.cost[2]==192 && s.cost[3]==192);
    puts("S1 diagnostics disabled: F6 preserved, no extra clock reads or E0 packets OK");
#endif
    // Count failed calls as well, without changing the isolation outcome.
    assert(s.map(sg,m,nullptr,nullptr)==CanoeIova::Mapped);
    assert(!s.release(m,false,nullptr) && !gate.held && s.d.phase()==s.d.Isolated);
    assert(s.drains==drains+1 && s.d.used);
#ifdef HES_S1_DIAG
    assert(s.calls[0]==2 && s.calls[1]==2);
#endif
}
'''
# Hold a real mutex until all eligible callers publish. Do not rely on
# scheduling or a time delay to make two releases overlap.
paired=code[:code.index('constexpr uint64_t rate=')]+r'''
constexpr uint64_t rate=19200000;
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>
using Lock=std::mutex;
Lock gate;
std::atomic<unsigned> arrivals{};
uint64_t hesDeviceClock(){static std::atomic<uint64_t> tick{};return ++tick;}
thread_local bool locked=false;
void IOLockLock(Lock *lock){++arrivals;lock->lock();locked=true;}
void IOLockUnlock(Lock *lock){locked=false;lock->unlock();}
std::atomic<unsigned> traces{};
void hes_record(const char *line){
    unsigned n,commands,leases;
    assert(!locked && sscanf(line,"MARK S1BATCH n=%u commands=%u leases=%u",&n,&commands,&leases)==3);
    assert(n && (!(n&(n-1)) || !(n%1024)) && commands>=3 && commands<=4);
    assert(leases>4 && leases<=2*commands);
    ++traces;
}
void waitFor(unsigned count){
    auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(arrivals<count){
        assert(std::chrono::steady_clock::now()<limit);
        std::this_thread::yield();
    }
}
'''+code[code.index('struct TestDomain : Board'):code.index('int main()')]+r'''
using Mapping=CanoeS1::Mapping;
CanoePool::Scatter pages(unsigned i,unsigned count=1){
    CanoePool::Scatter sg{};
    for(unsigned j=0;j<count;++j)
        assert(sg.append(0x234000000ull+(i*CanoePool::width+j)*4096,Board::base));
    return sg;
}
Mapping install(TestDomain &s,unsigned i){
    Mapping m{};
    assert(s.map(pages(i),m,nullptr,nullptr)==CanoeIova::Mapped);
    return m;
}
int main(){
    auto &s=hesUfsDomain;
    assert(s.prepare() && s.d.activate(s));
    auto start=s.drains;
    for(unsigned n:{1u,2u,3u,63u,64u}){
        Mapping leases[64]{};
        std::thread callers[64];
        bool ok[64]{};
        for(unsigned i=0;i<n;i++)leases[i]=install(s,i);
        gate.lock();arrivals=0;
        for(unsigned i=0;i<n;i++)
            callers[i]=std::thread([&,i]{ok[i]=s.release(leases[i],true,nullptr,true);});
        waitFor(n);
        assert(s.drains==start);
        for(unsigned i=0;i<n;i++){
            assert(s.returns[i].load()==TestDomain::ReturnSlot::Ready);
            assert(s.walk(leases[i].lease.bus)==pages(i).pa[0]);
        }
        gate.unlock();
        for(unsigned i=0;i<n;i++)callers[i].join();
        start+=(n+3)/4;
        assert(!s.d.used && s.drains==start);
        for(unsigned i=0;i<n;i++){
            assert(ok[i] && !s.walk(leases[i].lease.bus));
            assert(s.returns[i].load()==TestDomain::ReturnSlot::Free);
        }
    }
    assert(s.revokes[s.Joined]==98 && s.revokes[s.Answered]==98 && s.revokes[s.Solo]==1);
    assert(s.calls[1]==133 && s.d.stats[4]==133 && !s.revokes[s.Errors]);
    // A previous owner has not picked up its answer. A new generation
    // must never replace that answer or consume it as its own.
    auto m=install(s,0);
    s.returns[m.index].store(TestDomain::ReturnSlot::Failed);
    assert(s.release(m,true,nullptr,true) && s.revokes[s.Busy]==1);
    assert(s.returns[m.index].load()==TestDomain::ReturnSlot::Failed);
    s.returns[m.index].store(TestDomain::ReturnSlot::Free);
    // A rejected transaction must still drain alone. A completed dual
    // command can retire the pending single in the same sync.
    auto waiting=install(s,0),rollback=install(s,1);
    Mapping a{},b{};
    auto right=pages(3);
    assert(s.map(pages(2),a,&right,&b)==CanoeIova::Mapped);
    assert(s.returns[waiting.index].offer(waiting));
    assert(s.release(rollback,true,nullptr,false));
    assert(s.walk(waiting.lease.bus)==pages(0).pa[0] && s.revokes[s.Joined]==98);
    assert(s.release(a,true,&b,true) && s.revokes[s.Joined]==99);
    assert(s.returns[waiting.index].load()==TestDomain::ReturnSlot::Done);
    s.returns[waiting.index].store(TestDomain::ReturnSlot::Free);
    assert(s.drains==start+3 && !s.d.used);
    // Four commands include two singles and two duals. The older profile
    // must leave the second dual intact. The larger group can drain all six.
    auto one=install(s,0),two=install(s,1),three=install(s,2),four=install(s,3);
    auto five=install(s,4),six=install(s,5);
    assert(s.returns[one.index].offer(one));
    assert(s.returns[two.index].offer(two,&three));
    assert(s.returns[four.index].offer(four));
    assert(s.release(five,true,&six,true));
#ifdef HES_S1_FOUR_READS
    assert(!s.d.used && s.drains==start+4 && traces==1);
    for(auto i:{one.index,four.index,two.index}){
        assert(s.returns[i].load()==TestDomain::ReturnSlot::Done);
        s.returns[i].store(TestDomain::ReturnSlot::Free);
    }
#else
    assert(s.d.used==6 && s.drains==start+4);
    assert(s.returns[two.index].load()==TestDomain::ReturnSlot::Ready);
    assert(s.walk(two.lease.bus) && s.walk(three.lease.bus));
    for(auto i:{one.index,four.index,two.index})s.returns[i].store(TestDomain::ReturnSlot::Free);
    assert(s.release(two,true,&three,true) && !s.d.used && s.revokes[s.DualPrd]==1);
#endif
    // The same offered two-PRD commands on both profiles. Account for each
    // TLB leaf as well as each answer. Five commands must never drain as one.
    for(unsigned n:{3u,4u,5u,32u}){
        TestDomain f;
        assert(f.prepare() && f.d.activate(f));
        Mapping leases[64]{};
        std::thread workers[32];
        bool done[32]{};
        constexpr unsigned width=CanoePool::width;
        for(unsigned i=0;i<2*n;i+=2){
            auto more=pages(i+1,width);
            assert(f.map(pages(i,width),leases[i],&more,&leases[i+1])==CanoeIova::Mapped);
        }
        const auto before=f.drains,leaves=f.tlbivas;
        gate.lock();arrivals=0;
        for(unsigned i=0;i<n;i++)
            workers[i]=std::thread([&,i]{done[i]=f.release(leases[2*i],true,&leases[2*i+1],true);});
        waitFor(n);
        assert(f.drains==before && f.d.used);
        gate.unlock();
        for(unsigned i=0;i<n;i++){workers[i].join();assert(done[i]);}
        constexpr unsigned limit=CanoeS1::maxJoined/2;
        const unsigned groups=(n+limit-1)/limit;
        assert(!f.d.used && f.drains-before==groups && f.tlbivas-leaves==2*n*width);
        assert(f.revokes[f.Joined]==n-groups && f.revokes[f.Answered]==n-groups);
        assert(f.calls[1]==n && f.d.stats[4]==n*2 && !f.revokes[f.Errors]);
        for(unsigned i=0;i<2*n;i++){
            assert(!f.returns[i].load());
            for(unsigned j=0;j<width;++j)assert(!f.walk(leases[i].lease.bus+j*4096));
        }
        printf("S1: %u dual reads, %u leaf invalidations, drains=%u\n",n,2*n*width,groups);
    }
#ifdef HES_S1_FOUR_READS
    // A bad final lease or a failed sync keeps the entire group pinned.
    for(unsigned mode=0;mode<2;mode++){
        TestDomain f;
        assert(f.prepare() && f.d.activate(f));
        Mapping m[8]{};
        for(unsigned i=0;i<8;i++)m[i]=install(f,i);
        if(mode)++m[7].lease.generation;
        else f.timeout=true;
        for(unsigned i:{2u,4u,6u})assert(f.returns[i].offer(m[i],&m[i+1]));
        const auto prior=traces.load();
        assert(!f.release(m[0],true,&m[1],true));
        assert(f.d.used==255 && f.d.phase()==f.d.Isolated && traces==prior && !f.d.stats[4]);
        for(unsigned i:{2u,4u,6u})assert(f.returns[i].load()==TestDomain::ReturnSlot::Failed);
    }
#else
    assert(!traces);
#endif
    // Deterministically queue two dual-PRD callers before either gets the lock.
    for(unsigned mode=0;mode<3;mode++){
        TestDomain f;
        assert(f.prepare() && f.d.activate(f));
        Mapping x{},xx{},y{},yy{};
        constexpr unsigned width=CanoePool::width;
        auto x2=pages(1,width),y2=pages(3,width);
        assert(f.map(pages(0,width),x,&x2,&xx)==CanoeIova::Mapped);
        assert(f.map(pages(2,width),y,&y2,&yy)==CanoeIova::Mapped);
        const auto invalidated=f.tlbivas;
        for(auto lease:{x,xx,y,yy})
            for(unsigned j=0;j<width;++j)assert(f.walk(lease.lease.bus+j*4096));
        unsigned before=f.drains;
        if(mode==1)f.timeout=true;
        if(mode==2)yy.lease.generation++;
        gate.lock();arrivals=0;
        bool lOk=false,rOk=false;
        std::thread l([&]{lOk=f.release(x,true,&xx,true);});
        std::thread r([&]{rOk=f.release(y,true,&yy,true);});
        waitFor(2);
        gate.unlock();l.join();r.join();
        assert(f.revokes[f.Answered]==1 && f.calls[1]==2);
        assert(!f.returns[x.index].load() && !f.returns[y.index].load());
        if(!mode){
            assert(lOk && rOk && !f.d.used && f.drains==before+1);
            assert(f.revokes[f.Joined]==1 && f.d.stats[4]==4);
            assert(f.tlbivas-invalidated==4*width);
            for(auto lease:{x,xx,y,yy})
                for(unsigned j=0;j<width;++j)assert(!f.walk(lease.lease.bus+j*4096));
        }else{
            assert(!lOk && !rOk && f.d.used==15 && f.d.phase()==f.d.Isolated);
            assert(f.revokes[f.Errors]==2 && !f.d.stats[4]);
        }
    }
    checkSlot(3,false,rate);checkSlot(131,false,rate);checkSlot(3,true,rate);
    for(unsigned mode=0;mode<6;mode++){
        TestDomain f;
        assert(f.prepare() && f.d.activate(f));
        auto x=install(f,0),y=install(f,1);
        unsigned before=f.drains;
        if(mode==0)f.timeout=true;
        if(mode==1)f.lost=true;
        if(mode==2)y.lease.generation++;
        if(mode==3)f.cb[22]|=2;
        if(mode==4)y.lease.bus+=4096;
        gate.lock();arrivals=0;
        bool left=true,rightOk=true;
        std::thread l([&]{left=f.release(x,mode!=5,nullptr,true);});
        std::thread r([&]{rightOk=f.release(y,true,nullptr,true);});
        waitFor(2);
        if(mode==5)assert(f.returns[x.index].load()==TestDomain::ReturnSlot::Free);
        gate.unlock();l.join();r.join();
        assert(!left && f.d.phase()==f.d.Isolated && !f.revokes[f.Joined]);
        if(mode==5){
            // The other caller can finish independently before isolation.
            assert(f.walk(x.lease.bus) && f.revokes[f.Incomplete]==1 && !f.revokes[f.Answered]);
        }else{
            assert(!rightOk && f.d.used==3 && !f.d.stats[4]);
            assert(f.revokes[f.Answered]==1 && f.revokes[f.Errors]==2);
            assert(f.drains==before+unsigned(mode==0));
        }
        assert(f.calls[1]==2 && !f.returns[0].load() && !f.returns[1].load());
    }
    puts("S1 joined release: 133 singles, dual-PRD pair (112 pages, 1 drain), D8, reuse, rollback and isolation OK");
}
'''
join_flags=['-DHES_S1_DIAG=1','-DHES_S1_PAIR_RELEASE=1']
for flags in ([],join_flags[:1],join_flags,join_flags+['-DHES_S1_FOUR_READS=1']):
    with TemporaryDirectory() as tmp:
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        *flags,'-I',str(here),'-x','c++','-','-o',tmp+'/t'],
                       input=paired if len(flags)>=2 else code,text=True,check=True)
        subprocess.run([tmp+'/t'],check=True)
