"""Exercise the real admission/revoke wrappers with blocked page-in owners."""
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
board = (here/'test-canoe-s1.cpp').read_text().split('int main()')[0]
src = (here.parent/'display/canoe_s1.inc').read_text()
timers = src[src.index('    uint64_t cost['):src.index('    IOBufferMemoryDescriptor *pinned')]
wrappers = src[src.index('    hesufs::CanoeIova::Result map('):src.index('};\nstatic HesUfsDomain')]
cpp = board + r'''
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
using Lock=std::mutex;
using Map=CanoeS1::Mapping;
using Result=CanoeIova::Result;
Lock gate,admit;
thread_local bool waiter=false,locked=false;
std::atomic<unsigned> arrivals{};
void IOLockLock(Lock *l){
    if(waiter){++arrivals;admit.lock();admit.unlock();}
    l->lock();locked=true;
}
void IOLockUnlock(Lock *l){locked=false;l->unlock();}
uint64_t hesDeviceClock(){static std::atomic<uint64_t> clock{};return ++clock;}
void hes_record(const char *){assert(!locked);}
struct HesUfsDomain:Board {
    Lock *lock=&gate;
    CanoeS1 &s1=d;
    bool attached()const{return d.phase()==CanoeS1::Live;}
    unsigned publications=0;
    bool failPublish=false;
    bool publishTables(uint64_t base){
        ++publications;
        return !failPublish && ContextIO::publishTables(base);
    }
''' + timers + wrappers + r'''
};
static RootRead::Scratch working[25];
void scenario(unsigned n,unsigned mode){
    auto *domain=new HesUfsDomain;
    auto &s=*domain;
    assert(s.prepare() && s.d.activate(s));
    for(unsigned i=0;i<=n;i++)for(unsigned j=0;j<256;j++)
        working[i].pa[j]=0x180000000ull+(i*512+j)*4096;
    Map m[25]{};
    Result result[25]{};
    auto launch=[&](unsigned i,unsigned pages){
        result[i]=s.mapRoot(working[i].pa,pages,working[i].index,m[i]);
    };
    const bool mixed=mode!=0;
    if(mixed){
        launch(0,256);
        assert(result[0]==CanoeIova::Mapped);
    }
    unsigned before=s.publications,drains=s.drains,leaves=s.tlbivas;
    if(mode==4)working[1].pa[0]=working[0].pa[0];
    std::thread threads[24];
    arrivals=0;admit.lock();
    for(unsigned i=1;i<=n;i++)
        threads[i-1]=std::thread([&,i]{waiter=true;launch(i,mode==5?256:16);});
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(arrivals!=n){assert(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
    assert(s.publications==before);
    if(mixed){
        s.timeout=mode==2;
        s.failPublish=mode==3;
        s.lost=mode==6;
        const bool ok=mode!=2 && mode!=3 && mode!=6;
        assert(s.release(m[0],true,nullptr,true)==ok);
        assert(s.publications==before+1 && s.tlbivas==leaves);
        if(ok){
            assert(!s.walk(m[0].lease.bus) && s.drains==drains+1);
            assert(s.rootPiggyback==(n>4?4:n)-(mode==4?1:0));
        }
    }
    admit.unlock();
    for(unsigned i=0;i<n;i++)threads[i].join();
    for(auto &slot:s.installs)assert(slot.load()==HesUfsDomain::InstallSlot::Free);
    assert(s.rootCalls==n+mixed);
    assert(s.rootGroups+s.rootPeers<=s.rootCalls);
    assert(s.rootPiggyback+s.rootPeers<=s.rootCalls);
    if(!s.attached()){
        assert(mode==2 || mode==3 || mode==6);
        for(unsigned i=1;i<=n;i++)
            assert(result[i]==CanoeIova::Quarantined && !m[i].lease.bus);
        assert(s.d.used && s.d.phase()==CanoeS1::Isolated);
        delete domain;
        return;
    }
    if(n<=16 && mode!=5)assert(s.publications==before+(n+3)/4);
    unsigned mapped=0;
    for(unsigned i=1;i<=n;i++){
        if(result[i]==CanoeIova::Unavailable){
            assert((mode==4 && i==1) || mode==5);
            continue;
        }
        assert(result[i]==CanoeIova::Mapped);
        ++mapped;
        for(unsigned j=0;j<(mode==5?256u:16u);j++)
            assert(s.walk(m[i].lease.bus+4096*j)==working[i].pa[j]);
    }
    assert(mapped==(mode==5?6:mode==4?n-1:n));
    assert(s.rootPeers+s.rootGroups+s.rootPiggyback==mapped+mixed);
    if(!mixed)assert(s.rootPiggyback==0);
    for(unsigned i=1;i<=n;i++)if(result[i]==CanoeIova::Mapped)
        assert(s.release(m[i],true,nullptr,true) && !s.walk(m[i].lease.bus));
    assert(s.tlbivas-leaves==(mode==5?0:16*mapped));
    assert(!s.d.used && s.drains==drains+mapped+mixed);
    delete domain;
}
void installFirst(unsigned n,bool dual,unsigned fail){
    // Hold the completed DMA owners outside the lock. A fresh admission
    // must publish one disjoint group and answer all of them exactly once.
    auto *domain=new HesUfsDomain;
    auto &s=*domain;
    assert(s.prepare() && s.d.activate(s));
    Map m[9]{};
    auto launch=[&](unsigned i){
        for(unsigned j=0;j<32;++j)working[i].pa[j]=0x188000000ull+(i*64+j)*4096;
        return s.mapRoot(working[i].pa,32,working[i].index,m[i]);
    };
    unsigned prior=n*(1+dual);
    for(unsigned i=0;i<prior;++i)assert(launch(i)==CanoeIova::Mapped);
    unsigned before=s.publications,drains=s.drains;
    arrivals=0;admit.lock();
    bool result[4]{};
    std::thread threads[4];
    for(unsigned i=0;i<n;++i)threads[i]=std::thread([&,i]{
        waiter=true;
        result[i]=s.release(m[i],true,dual?&m[n+i]:nullptr,true);
    });
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(arrivals!=n){assert(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
    s.timeout=fail==1;
    s.failPublish=fail==2;
    s.lost=fail==3;
    auto rc=launch(prior);
    assert(s.publications==before+1);
    if(fail)assert(rc==CanoeIova::Quarantined && !m[prior].lease.bus && !s.attached());
    else{
        assert(rc==CanoeIova::Mapped && s.rootPiggyback==1 && s.drains==drains+1);
        for(unsigned i=0;i<prior;++i){
            assert(!s.walk(m[i].lease.bus) && m[prior].lease.bus!=m[i].lease.bus);
        }
        assert(s.walk(m[prior].lease.bus)==working[prior].pa[0]);
    }
    admit.unlock();
    for(unsigned i=0;i<n;++i){threads[i].join();assert(result[i]==!fail);}
    for(auto &slot:s.returns)assert(slot.load()==HesUfsDomain::ReturnSlot::Free);
    assert(s.publications==before+1 && s.revokes[s.Answered]==n);
    if(!fail){
        assert(s.revokes[s.Joined]==n-1 && s.release(m[prior],true,nullptr,true));
        assert(!s.d.used);
    }else assert(s.revokes[s.Errors]==n && s.d.used);
    delete domain;
}
int main(){
    for(unsigned n:{1u,4u,7u,16u,24u}){scenario(n,0);scenario(n,1);}
    for(unsigned mode:{2u,3u,4u,6u})scenario(4,mode);
    scenario(8,5);
    for(unsigned f=0;f<=3;++f){
        installFirst(1,false,f);
        installFirst(4,false,f);
        installFirst(CanoeS1::maxJoined/2,true,f);
    }
    puts("UFS CB0: 1..24 readers, admission and revoke in either order, dual PRDs, saturation and isolation OK");
}
'''
with tempfile.TemporaryDirectory(prefix='hes-root-batch-') as d:
    exe=Path(d)/'replay'
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
        '-Wno-unused-function','-fno-exceptions','-fno-rtti','-I',here,
        '-DHES_ROOT_STAGE','-DHES_S1_PAIR_RELEASE','-DHES_S1_DIAG',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-o',exe,'-x','c++','-'],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True,timeout=30)
