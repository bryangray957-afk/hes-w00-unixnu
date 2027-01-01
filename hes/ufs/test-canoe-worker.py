"""Run the driver's real sampler against a mock mailbox, temperature and XNU clock."""
import os
from pathlib import Path
import subprocess,sys,tempfile
here=Path(__file__).resolve().parent
source=(here.parent/'display/canoe_perf.inc').read_text()
mock=(here/'test-canoe-perf.cpp').read_text().split('int main()')[0]
prefix=r'''
Firmware fw;
unsigned storageFail=0,nextMs=0;
uint64_t nowMs=0;
struct { unsigned submittedCommands=0; } canoeIO;
#ifdef HES_UI_MEMLAT
#define HES_DAILY_ROUTES 1
unsigned storageReads=0;
extern "C" { uint64_t hes_async_stats[13]{}; }
#endif
#define HES_STORE_PROBE 1
#define HES_INTERACTIVE_CPU 1
#define HES_UFS_IDLE_OPP 1
using thread_call_param_t=void *;
using thread_call_t=void (*)(void*,void*);
enum { THREAD_CALL_OPTIONS_ONCE=1,THREAD_CALL_PRIORITY_KERNEL=2 };
thread_call_t thread_call_allocate_with_options(thread_call_t fn,void*,int,int flags){
    assert(flags==THREAD_CALL_OPTIONS_ONCE);return fn;
}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t*1000000;}
uint64_t mach_absolute_time(){return nowMs;}
#ifdef HES_EDGE_INPUT
void clock_interval_to_absolutetime_interval(unsigned ms,unsigned scale,uint64_t *end){
    assert(scale==1000000);*end=ms;
}
#endif
void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *end){
#ifdef HES_BALDUR_DESKTOP
    if(scale==1000){assert(ms==25);*end=nowMs+1;return;} // Round up on the ms test clock.
#endif
    assert(scale==1000000);*end=nowMs+ms;
}
void thread_call_enter_delayed(thread_call_t,uint64_t end){nextMs=unsigned(end-nowMs);}
#ifdef HES_UI_MEMLAT
constexpr unsigned NSEC_PER_MSEC=1000000;
unsigned mlQueued;
void thread_call_enter(thread_call_t fn){assert(fn);++mlQueued;}
#endif
unsigned thermal[128]{};
'''
a=source.index('    struct Window')
b=source.index('    } sram,tx,temp[2];')+len('    } sram,tx,temp[2];')
c=source.index('    unsigned read(')
d=source.index('    int temperature()')
source=source[:a]+'''    struct Window {
        unsigned *base=nullptr;
        bool open(uint64_t,unsigned){base=thermal;return true;}
        void close(){base=nullptr;}
    } sram,tx,temp[2];
'''+source[b:c]+'''    unsigned read(unsigned off){return fw.read(off);}
    void write(unsigned off,unsigned v){fw.write(off,v);}
    bool stalePrime=false;
#ifdef HES_PRIME_FC
    bool openPrime(){++maps;return allowMap;}
    void closePrime(){++closes;}
    void setPrime(unsigned code){
        assert(maps==1 && allowMap && code>=1 && code<=6);
        ++doorbells;
        if(!ignore)fw.level[1]=code;
    }
#endif
    void ring(){
#ifdef HES_PRIME_FC
        auto msg=fw.ram[6]&255;
        auto d=fw.ram[7];
        if(msg==2 || msg==11){
            assert(!fw.ram[1] && fw.ram[5]==(msg==2?8:12));
            assert(msg==2 ? d==7 : d==1 && fw.ram[8]==7);
            ++fw.rings;
            if(lostMsg==msg)return;
            fw.ram[1]=1;fw.ram[7]=denyMsg==msg?~0u:0u;
            if(wrongToken==msg)fw.ram[6]^=1u<<18;
            fw.ram[5]=(msg==2?12:8+4*fcWords);
            if(msg==2)fw.ram[8]=attributes;
            else for(unsigned i=0;i<11;++i)fw.ram[8+i]=descriptor[i];
            return;
        }
#endif
        bool stale=stalePrime && (fw.ram[6]&255)==8 && fw.ram[7]==1 && fw.level[1]==5;
        fw.ring();
#ifdef HES_PRIME_FC
        if(msg==3 && d==1)fw.ram[8]=domainAttr;
#endif
        if(stale){fw.ram[8]=2;stalePrime=false;}
    }
    void delay(unsigned us){(void)us;
#ifdef HES_PRIME_FC
        if(us==800)++rateDelays;
#endif
    }
'''+source[d:]
main=r'''
int main(){
    auto &w=hesPerf;
    hes_cpu_hint(true,0);assert(!nextMs);
    w.start();
    auto step=[&](unsigned count,unsigned expected=5){
        canoeIO.submittedCommands+=count;
        w.kick();
        assert(nextMs==expected);
        nowMs+=nextMs;
        nextMs=0;
        w.task(&w,nullptr);
        assert(!w.stats[1]);
    };
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    // No Dock publication, a long stream of light boot traffic.
    for(unsigned i=0;i<14000;++i)step(1+i%128);
    assert(!fw.writes && !w.stats[2] && fw.level[0]==2 && fw.level[1]==2);
    step(0);assert(!nextMs);
    step(129);assert(nextMs==5 && fw.level[0]==4 && fw.level[1]==5);
    unsigned requests=fw.rings;
    step(100);assert(fw.rings==requests);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT+41;
    step(150);assert(w.stats[2]==0 && fw.level[1]==2);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_WARM-20;
    for(unsigned i=0;i<199;i++)step(150);
    assert(!w.stats[2] && fw.writes==4);
    step(150);assert(w.stats[2]==1);
    thermal[40]=~0u;
    step(0);assert(!nextMs && !w.stats[2] && int(w.stats[6])==-1000);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL+50;
    step(150);assert(!w.stats[2]);
    nowMs+=1000;
    step(150);assert(w.stats[2]==1);
    storageFail=1;
    step(150);assert(fw.level[0]==2 && fw.level[1]==2);
    step(0);assert(!nextMs);
    storageFail=0;
    hes_cpu_hint(false,24);assert(!nextMs);
    hes_ws_cpu_hint();assert(!nextMs);
    nowMs+=46;hes_ws_cpu_hint();assert(!nextMs);
    nowMs+=45;hes_ws_cpu_hint();assert(nextMs==5);
    step(0);
    assert(w.stats[2]==3 && fw.level[0]==4 && fw.level[1]==3);
    hes_cpu_hint(false,55);step(0);
    assert(w.stats[2]==1 && fw.level[1]==5);
    for(unsigned i=0;i<20;i++)step(0);
    hes_cpu_hint(false,54);
    for(unsigned i=0;i<22;i++)step(0);
    assert(w.stats[2]==1);
    step(0);assert(w.stats[2]==3 && fw.level[1]==3);
    for(unsigned i=0;i<13;i++)step(0);
    assert(!nextMs && fw.level[0]==2 && fw.level[1]==2);
    hes_cpu_hint(true,0);assert(nextMs==1);
    hes_cpu_hint(false,55);assert(nextMs==1);
    unsigned prior=fw.writes;
    step(0,1);
    for(unsigned i=1;i<20;i++)step(0);
    assert(w.stats[2] && fw.writes==prior+2);
    hes_cpu_hint(false,55);
    for(unsigned i=0;i<43;i++)step(0);
    assert(w.stats[2] && fw.writes==prior+2);
    step(0);assert(!nextMs && fw.writes==prior+4);
    hes_cpu_hint(true,0);step(0,1);assert(w.stats[2]);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT;
    step(0);assert(!w.stats[2] && fw.level[0]==2 && fw.level[1]==2);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    for(unsigned i=0;i<51;i++)step(0);
    assert(!nextMs && !w.stats[2]);
    puts("HES UI wake without storage, GPU extension, expiry and thermal rollback OK");
    puts("PDP worker boot, desktop, no duplicate request, temperature and storage failure restore OK");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    file=Path(tmp)/'worker.cpp'
    file.write_text(mock+prefix+source+main)
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-I',here,str(file),'-o',tmp+'/test'],check=True)
    subprocess.run([tmp+'/test'],check=True)

load_test=r'''
extern "C" {
void *hes_processors[8]={};
void hes_cpu_ticks(void *p,unsigned *ticks){
    auto *src=static_cast<unsigned *>(p);
    for(unsigned i=0;i<4;i++)ticks[i]+=src[i];
}
}
int main(){
    auto &w=hesPerf;
    w.start();
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    unsigned ticks[8][4]{};
    for(unsigned i=0;i<8;i++)hes_processors[i]=ticks[i];
    auto step=[&](unsigned n,unsigned expected=5){
        canoeIO.submittedCommands+=n;
        if(n)w.kick();
        assert(nextMs==expected);
        nowMs+=nextMs;nextMs=0;
        w.task(&w,nullptr);assert(!w.stats[1]);
    };
    auto window=[&](unsigned busy){
        for(auto &c:ticks)c[2]+=10;
        ticks[7][2]-=busy;ticks[7][0]+=busy;
        for(unsigned j=0;j<20;j++)step(0);
    };
    ticks[7][0]=~3u;
    step(8);assert(!fw.writes);
    window(8);assert(w.stats[2] && w.demand.peak==80 && fw.writes==2);
    window(5);assert(w.stats[2] && fw.writes==2);
    window(4);assert(!w.stats[2] && fw.writes==4);
    window(10);assert(w.stats[2]);
    hes_processors[7]=nullptr;window(10);assert(!w.stats[2]);
    hes_processors[7]=ticks[7];window(10);assert(!w.stats[2]);
    window(10);assert(w.stats[2]);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT+10;window(10);assert(!w.stats[2]);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    for(unsigned i=0;i<9;i++){window(10);assert(!w.stats[2]);}
    window(10);assert(w.stats[2]);window(10);
    window(10);assert(!w.stats[2] && !nextMs && !w.demand.valid);
    assert(fw.level[0]==2 && fw.level[1]==2);
    hes_cpu_hint(true,0);step(0,1);assert(w.stats[2]);
    // No storage, stale tick source. The hint expires independently.
    for(unsigned i=0;i<52;i++)step(0);
    assert(!w.stats[2]);
    puts("CPU load: busiest core, wrap, hysteresis, missing CPU, thermal veto, bounded expiry OK");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    file=Path(tmp)/'load.cpp'
    file.write_text(mock+prefix+source+load_test)
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-DHES_CPU_LOAD','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-I',here,str(file),'-o',tmp+'/test'],check=True)
    subprocess.run([tmp+'/test'],check=True)

ui_test=load_test.split('int main()')[0]+r'''
unsigned level=0, calls=0;
bool locked=true;
extern "C" bool hes_gpu_ui_vote(unsigned mode){
    calls++;
    if(locked)return false;
    level=mode;
    return true;
}
int main(int argc,char **){
    auto &w=hesPerf;
    w.start();thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    unsigned ticks[8][4]{};
    for(unsigned i=0;i<8;i++)hes_processors[i]=ticks[i];
    auto step=[&](){
        assert(nextMs);nowMs+=nextMs;nextMs=0;
        w.task(&w,nullptr);
    };
    if(argc>1){
        w.stalePrime=true;
        w.kick();step();
        assert(w.checkPrime && w.perf.cpu[1].current==2);
        assert(w.primeLog[1]==2500000 && w.primeLog[2]==3000000);
        assert(w.primeLog[3]==5 && w.primeLog[4]==2 && w.primeLog[5]==1000000);
        unsigned reads=w.primeLog[6];
        assert(!(w.primeSeq&1));
        unsigned rings=fw.rings,writes=fw.writes;
        assert(w.gpuPending && !level && w.stats[2]==1);
        if(argc>2){
            fw.level[1]=2;
            step();
            assert(w.checkPrime==3 && fw.rings==rings+1);
            for(unsigned i=0;i<199;i++)step();
            assert(fw.rings==rings+1);
            for(unsigned i=0;i<650;i++)step();
            assert(w.primeLog[6]==reads+4 && w.primeLog[4]==2);
            assert(!w.checkPrime && fw.rings==rings+4 && fw.writes==writes);
            return 0;
        }
        locked=false;step();assert(level==1 && !w.gpuPending);
        assert(!w.checkPrime && w.perf.cpu[1].current==5 && fw.rings==rings+1 && fw.writes==writes);
        assert(w.primeLog[6]==reads+1 && w.primeLog[4]==5);
        step();assert(fw.rings==rings+1);
        return 0;
    }
    w.kick();step();
    assert(w.gpuPending && !level && w.stats[2]==1);
    locked=false;step();assert(level==1 && !w.gpuPending);
    while(nowMs<w.bootEnd)step();
    assert(!level && !w.stats[2] && calls==3);
    auto window=[&](unsigned i,unsigned busy){
        for(auto &c:ticks)c[2]+=10;
        ticks[i][2]-=busy;ticks[i][0]+=busy;
        for(unsigned n=0;n<20;n++)step();
    };
    window(2,6);assert(w.stats[2]==4 && fw.level[0]==4 && fw.level[1]==2);
    window(7,8);assert(w.stats[2]==5 && fw.level[0]==2 && fw.level[1]==5);
    hes_cpu_hint(true,0);step();assert(level==2 && w.stats[2]==1);
    locked=true;thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT;step();
    assert(!w.stats[2] && level==2 && w.gpuPending);
    locked=false;step();assert(!level && !w.gpuPending);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    for(unsigned n=0;n<600 && nextMs;n++)step();
    assert(!nextMs && !level);
    hes_cpu_hint(false,35);step();assert(level==1 && w.stats[2]==3);
    storageFail=1;step();assert(!level && !w.stats[2]);
    puts("UI boot expiry, 6+2 independent demand, touch, lock contention, heat and fault rollback OK");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    file=Path(tmp)/'ui.cpp'
    file.write_text(mock+prefix+source+ui_test)
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-DHES_CPU_LOAD','-DHES_UI_POWER','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-I',here,str(file),'-o',tmp+'/test'],check=True)
    subprocess.run([tmp+'/test'],check=True)
    subprocess.run([tmp+'/test','stale'],check=True)
    subprocess.run([tmp+'/test','stale','persistent'],check=True)

# Exercise the actual sampler with UI voting enabled and disabled. The optional
# FC descriptor is never used as a generic physical mapping request.
fc_prefix=r'''
#ifdef HES_C4
static bool retention;
extern "C" void hes_c4_cancel(){retention=false;}
extern "C" bool hes_c4_sample(bool parked,unsigned,unsigned *stats){
    retention=parked;
    stats[0]=255;stats[1]=254;stats[2]=90;stats[3]=88;stats[4]=0;
    return true;
}
#endif
#include <cstring>
#include <cstdlib>
unsigned maps,closes,doorbells,rateDelays,lostMsg,denyMsg,wrongToken;
unsigned domainAttr=0xea000000,attributes=1,fcWords=11;
unsigned descriptor[11]={5,800,0x1a980118,0,4,0x1a98011c,0,15,0,0,0};
bool allowMap=true,ignore=false;
unsigned diagnosticCount,launchCount;
#ifdef HES_BALANCED_DVFS
unsigned hes_dock_snapshot[7]{},mockClass=2,observations=0,reports=0,tables=0;
void *current_thread(){return &mockClass;}
#endif
#ifdef HES_EXEC_VOTE
extern "C" { uint64_t hes_foreground_exec_tick=0; }
unsigned execVotes;
#endif
extern "C" void hes_record(const char *line){
#ifdef HES_UI_MEMLAT
    if(!strncmp(line,"MARK MEMLAT ",12)){assert(strlen(line)<96);return;}
    if(!strncmp(line,"MARK ROOT RATE ",15)){assert(strlen(line)<80);return;}
#endif
#ifdef HES_C4
    if(!strncmp(line,"MARK C4 ",8)){assert(strstr(line,"sgi=ff mask=fe in=90 out=88 err=0"));return;}
#endif
#ifdef HES_IDLE_POWER
    if(!strncmp(line,"MARK OPP idle ",14)){assert(strlen(line)<95);return;}
#endif
#ifdef HES_EDGE_INPUT
    if(!strncmp(line,"MARK EDGE CPU ",14) || !strncmp(line,"MARK DAILY EDGE ",16)){
        assert(strlen(line)<95);return;
    }
#endif
#ifdef HES_BALANCED_DVFS
    if(!strncmp(line,"MARK OPP ",9)){
        assert(!strcmp(line,"MARK OPP top=4000000/4000000 cap=4000000/4000000 prime4=0"));
        ++tables;return;
    }
    if(!strncmp(line,"MARK DVFS ",10)){
        unsigned ms,n,bg,q,cut,off,pk;
        assert(strlen(line)<95 && sscanf(line,"MARK DVFS ms=%u n=%u bg=%u qos=%u cut=%u off=%u pk=%u",
            &ms,&n,&bg,&q,&cut,&off,&pk)==7);
        assert(n && bg+q<=n && off<=cut && cut<=bg+q && pk<=2047);
        ++reports;return;
    }
#endif
#ifdef HES_EXEC_VOTE
    if(!strncmp(line,"MARK EXECBOOST input=",21)){assert(strlen(line)<95);++execVotes;return;}
#endif
    if(!strncmp(line,"MARK LAUNCH input=",18)){assert(strlen(line)<95);++launchCount;return;}
    assert(!strncmp(line,"MARK PDP fc=",12));
    assert(strlen(line)<95);++diagnosticCount;
}
'''
fc_main=ui_test.split('int main(')[0]+r'''
int main(int argc,char **argv){
    using G=hesufs::CanoeGovernor;
    using P=hesufs::CanoePerf;
    assert(G::floor(0,3600000,true,false,false,false,false,false)==2952000);
    assert(G::floor(1,4396800,false,false,true,false,false,false)==2857920);
    assert(G::floor(1,4396800,false,false,false,false,true,false)==1758720);
    assert(G::floor(1,4396800,false,false,false,true,false,false)==3250000);
    assert(G::floor(1,4396800,false,true,false,false,false,true)==2668800);
    assert(!G::floor(0,3600000,false,false,false,false,false,false));
    auto &w=hesPerf;
    int test=argc>1?atoi(argv[1]):0;
    switch(test){
        case 1:domainAttr&=~(1u<<27);break;
        case 2:domainAttr&=~(1u<<25);break;
        case 3:domainAttr&=~(1u<<31);break;
        case 4:attributes=0;break;
        case 5:denyMsg=2;break;
        case 6:denyMsg=11;break;
        case 7:allowMap=false;break;
        case 8:fcWords=10;break;
        case 9:lostMsg=11;break;
        case 10:wrongToken=2;break;
        case 11:ignore=true;break;
        case 12:w.stalePrime=true;break;
        case 13:descriptor[1]=1000;break;
        default:if(test>=20){
            unsigned i=test-20;assert(i<11);
            if(i==1)descriptor[1]=1001;
            else descriptor[i]^=1;
        }
    }
    w.start();locked=false;
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    unsigned ticks[8][4]{};
    for(unsigned i=0;i<8;i++)hes_processors[i]=ticks[i];
    auto step=[&](){
        assert(nextMs);nowMs+=nextMs;nextMs=0;w.task(&w,nullptr);
    };
    w.kick();step();
#ifdef HES_PRIME_FC
    if(test==9 || test==10){
        assert(w.perf.error==unsigned(test==9?0x40b:0x202));
        assert(!maps && !doorbells && !fw.writes && !nextMs);
        unsigned before=fw.rings;w.kick();assert(fw.rings==before && !nextMs);return 0;
    }
    if(test==11){
        assert(w.perf.fast==P::Mismatch && !w.perf.cpu[1].owned && doorbells==1);
        for(unsigned i=0;i<800;i++)step();
        assert(doorbells==1 && !w.checkPrime);
        thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT;step();
        assert(fw.level[0]==2 && fw.level[1]==2 && doorbells==1);
        thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
        for(unsigned i=0;i<201;i++)step();
        assert(fw.level[1]==5 && doorbells==1);return 0;
    }
    if(test && test!=12 && test!=13 && test!=14){
        assert(!w.perf.error && !w.perf.hasFast() && !doorbells && maps==unsigned(test==7));
        assert(fw.writes==2 && fw.level[1]==5);return 0;
    }
    assert(w.perf.fast==P::Confirmed && doorbells==1 && fw.writes==1);
    assert(rateDelays==unsigned(test!=13) && w.perf.cpu[1].owned);
#else
    (void)sizeof(P);
    assert(!doorbells && fw.writes==2);
#endif
    assert(diagnosticCount && !level && !calls && !w.perf.error);
    assert(fw.level[0]==6 && fw.level[1]==5);
    unsigned initial=fw.rings;
    hes_ws_cpu_hint();step();
    assert(fw.rings==initial);
#ifdef HES_UI_POWER
    assert(level==1 && calls==1);
#endif
    while(nowMs<w.bootEnd)step();
    assert(fw.level[0]==2 && fw.level[1]==2 && !level);
#ifdef HES_PANEL_WAKE
    if(test==14){
        const uint64_t start=nowMs;
        const unsigned writes=fw.writes;
        w.wsReady=0;
        thermal[40]=(1u<<21)|610;
        hes_gpu_panel_wake(true);
        step();assert(!level && w.panelWake.until==start+1600);
        w.wsReady=1;
        locked=true;step();assert(!level && w.gpuPending);
        locked=false;step();assert(level==2 && !w.gpuPending);
        thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;step();assert(level==1);
        thermal[40]=(1u<<21)|hesufs::HES_THERM_WARM;step();assert(!level);
        thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL+20;step();assert(level==1);
        storageFail=1;step();assert(!level);
        storageFail=0;step();assert(level==1);
        while(nowMs+nextMs<start+1600){step();assert(level);}
        step();assert(!level && nowMs>=start+1600 && fw.writes==writes);
        hes_gpu_panel_wake(true);step();assert(level);
        hes_gpu_panel_wake(false);step();assert(!level);
        hes_gpu_panel_wake(true);thermal[40]=~0u;step();assert(!level && w.policy.hot);
        return 0;
    }
#endif
    auto window=[&](unsigned i,unsigned busy){
        for(auto &c:ticks)c[2]+=10;
        ticks[i][2]-=busy;ticks[i][0]+=busy;
        for(unsigned n=0;n<20;n++)step();
    };
    window(1,6);assert(w.stats[2]==4 && fw.level[0]==6 && fw.level[1]==2);
    window(6,8);assert(w.stats[2]==5 && fw.level[0]==2 && fw.level[1]==5);
    window(6,4);assert(!w.stats[2] && fw.level[1]==2);
    hes_client_cpu_hint();step();hes_client_cpu_hint();step();
    assert(w.stats[2]==3 && fw.level[0]==4 && fw.level[1]==3);
    hes_cpu_hint(true,0);step();assert(fw.level[0]==6 && fw.level[1]==5);
#ifdef HES_UI_POWER
    assert(level==2);
#else
    assert(!level && !calls);
#endif
    hes_cpu_hint(false,55);step();
    assert(fw.level[0]==6 && fw.level[1]==6);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_WARM+5;step();
    assert(fw.level[0]==4 && fw.level[1]==5);
#ifdef HES_UI_POWER
    assert(level==1);
#endif
    thermal[40]=(1u<<21)|hesufs::HES_THERM_WARM-25;step();assert(w.warm);
#ifdef HES_LAUNCH_IO
    unsigned baselineWrites=fw.writes;
    for(unsigned i=0;i<24;i++){
        hes_cpu_hint(false,55);
        thermal[40]=(1u<<21)|(i%2?hesufs::HES_THERM_WARM+5:hesufs::HES_THERM_COOL+45);step();assert(w.warm);
    }
    assert(fw.writes==baselineWrites);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL+50;
    for(unsigned i=0;i<80;i++){
        if(!(i%20))hes_cpu_hint(false,55);
        step();assert(w.warm);
    }
    step();assert(!w.warm && fw.level[1]==6);
    while(nextMs)step();
    // Background I/O without input and a short input without I/O.
    canoeIO.submittedCommands+=512;w.kick();step();assert(!launchCount);
    hes_cpu_hint(true,0);step();
    for(unsigned i=0;i<105;i++)step();
    canoeIO.submittedCommands+=128;step();assert(!launchCount);
    // A counter wrap is ordinary, and reads before the input do not count.
    canoeIO.submittedCommands=~31u;hes_cpu_hint(true,0);step();
    canoeIO.submittedCommands+=95;step();assert(!launchCount);
    ++canoeIO.submittedCommands;step();assert(launchCount==1);
#ifdef HES_EXEC_VOTE
    {
        auto saved=nowMs;
        HesPerfWorker probe{};
        auto vote=[&](uint64_t t,bool allow=true,bool boot=false){
            return probe.launchVote(t,0,hesufs::HES_THERM_COOL,allow,boot);
        };
        hes_foreground_exec_tick=10000;assert(!vote(10000));
        probe.lastInput.extend(11000);
        hes_foreground_exec_tick=12000;assert(!vote(12001,false));assert(!vote(12002));
        hes_foreground_exec_tick=13000;assert(!vote(13001,true,true));
        hes_foreground_exec_tick=14000;assert(!vote(14601));
        hes_foreground_exec_tick=17001;assert(!vote(17002));
        probe.lastInput.extend(20000);
        probe.retryAfter=23480;
        hes_foreground_exec_tick=23236;
        nowMs=23236;assert(!vote(nowMs));
        nowMs=23480;assert(vote(nowMs));assert(execVotes==1);
        assert(probe.launchUntil==25080 && probe.retryAfter==26680);
        hes_foreground_exec_tick=24000;assert(vote(24001));
        assert(!vote(25080) && execVotes==1);
        probe.lastInput.extend(27000);
        hes_foreground_exec_tick=28000;nowMs=28001;assert(vote(nowMs));
        assert(execVotes==2 && !vote(28002,false) && !probe.launchUntil);
        // Replay the two observed input / storage vote / exec triples.
        probe.lastInput.extend(253111);
        probe.retryAfter=253391+3200;
        probe.launchUntil=253391+1600;
        hes_foreground_exec_tick=256347;
        nowMs=256347;assert(!vote(nowMs));
        nowMs=256591;assert(vote(nowMs) && execVotes==3);
        probe.lastInput.extend(328934);
        probe.retryAfter=329303+3200;
        probe.launchUntil=329303+1600;
        hes_foreground_exec_tick=331341;
        nowMs=331341;assert(!vote(nowMs));
        nowMs=332503;assert(!vote(nowMs) && execVotes==3);
        hes_foreground_exec_tick=0;nowMs=saved;
    }
#endif
    uint64_t until=w.launchUntil;
    while(nowMs+5<until){
        step();assert(fw.level[0]==6 && fw.level[1]==6);
        if(nowMs+1000<until && nowMs+1200>until)assert(!level);
    }
    step();assert(fw.level[0]==2 && fw.level[1]==2);
    hes_cpu_hint(true,0);step();canoeIO.submittedCommands+=128;step();assert(launchCount==1);
    while(nextMs)step();
    hes_cpu_hint(true,0);step();canoeIO.submittedCommands+=128;step();assert(launchCount==2);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT;step();assert(!w.launchUntil && !level && !w.stats[2]);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    for(unsigned i=0;i<205;i++)step();
    hes_cpu_hint(false,55);step();assert(fw.level[1]==6);
#else
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL+50;step();assert(!w.warm && fw.level[1]==6);
#endif
    fw.level[1]=4; // firmware has replaced our vote
    storageFail=1;step();
    assert(!w.stats[2] && !level && fw.level[0]==2 && fw.level[1]==4 && !w.perf.cpu[1].owned);
    storageFail=0;step();assert(w.stats[2]);
    thermal[40]=~0u;step();
    assert(fw.level[0]==2 && fw.level[1]==4 && !level && !w.stats[2]);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;
    while(nextMs)step();
    assert(!w.perf.error && !nextMs && !w.warm);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    file=Path(tmp)/'iceland.cpp'
    file.write_text(mock+prefix+fc_prefix+source+fc_main)
    for fc,gpu,launch in [(0,0,0),(1,0,0),(1,1,0),(1,1,1),(1,1,2)]:
        flags=['-DHES_CPU_LOAD','-DHES_ICELAND_DVFS']
        if launch: flags.append('-DHES_LAUNCH_IO')
        if launch==2: flags.append('-DHES_EXEC_VOTE')
        if fc: flags.append('-DHES_PRIME_FC')
        if gpu: flags.extend(['-DHES_UI_POWER','-DHES_PANEL_WAKE'])
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17',*flags,'-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',here,
                        str(file),'-o',tmp+'/test'],check=True)
        cases=[*range(14),*range(20,31)] if fc else [0]
        if gpu: cases.append(14)
        for case in cases:
            subprocess.run([tmp+'/test',str(case)],check=True,timeout=10)
        print(f'Iceland cluster votes, descriptor allowlist, readback, restoration FC={fc} GPU={gpu} launch={launch}: {len(cases)} cases OK')

# Exercise the real XNU submitter observation and serialized worker. The
# synthetic OPP codes are evenly spaced by 500 MHz in this mock only.
balanced=fc_main.split('int main(')[0]+r'''
#ifdef HES_EDGE_INPUT
static int mockCpu;
extern "C" {
    uint64_t hes_edge_input_until=0;
    unsigned hes_edge_input_seen=0;
    int hes_current_cpu(void){return mockCpu;}
#ifdef HES_WS_OVERLAP
    unsigned hes_dpu_counts[7]{};
#ifdef HES_BLANK_PACE
    unsigned hes_panel_blanked=0;
#endif
    static bool utility;
    bool hesBackgroundSubmit(){return utility;}
#endif
}
#endif
#ifdef HES_BALDUR_DESKTOP
extern "C" unsigned hes_panel_gpu(){return level==7?0x90d:level==6?0x90e:level==3?1:level==2?11:level==1?7:3;}
#ifdef HES_MOTION_GPU
static uint64_t xo=0;
extern "C" uint64_t hes_gpu_busy_ticks(){return xo;}
static uint64_t costStamp=0;
extern "C" uint64_t hes_ws_cost_stamp(){return costStamp;}
#endif
#endif
#if defined(HES_FRAME_VOTE) || defined(HES_SYNC_PAIR)
extern "C" { unsigned hes_panel_dark=0; }
#endif
extern "C" unsigned hesPerfClass(void *thread){
    ++observations;assert(thread==&mockClass);return mockClass;
}
int main(){
    using B=hesufs::DesktopBudget;
    const int cool=hesufs::HES_THERM_COOL,warm=hesufs::HES_THERM_WARM;
#ifdef HES_UI_MEMLAT
    {
        hesufs::ForegroundReads pressure{};
        auto poll=[&](uint64_t ms,unsigned p,int peak=669,bool lit=true,bool warm=false,
                      uint64_t key=1000,uint64_t launch=0){
            return pressure.sample(ms,p,key,launch,peak,lit,warm);
        };
        // CCHGRs: 721 direct commands in 684 ms would miss the old gate.
        assert(!poll(5000,30000) && !poll(5005,30480));
        assert(poll(5010,31000) && poll(5015,31530));
        assert(poll(5032,31530) && poll(5049,31530) && !poll(5063,31530));
        assert(!poll(5098,50000)); // no synthetic spike after parking
        assert(poll(5103,50512));
        assert(!poll(5104,50512,700));
        assert(!poll(5110,51536) && !poll(5115,52048,cool,false));
        assert(!poll(5120,53000) && !poll(5125,54024,cool,true,true));
        assert(!poll(5130,55000) && !poll(5135,56024,-1));
        assert(!poll(5140,57000) && !poll(5145,59000,600,true,false,0,0));
        assert(!poll(5150,60000) && !poll(5155,60001,cool-30));
        assert(!poll(6995,61025) && !poll(7000,61537)); // expired input
        assert(!poll(7010,~255u,610,true,false,1000,2000));
        assert(poll(7015,256,610,true,false,1000,2000));
        assert(!poll(7020,0,610,true,false,1000,2000)); // reset
        assert(!poll(8000,1000,600,true,false,8000));
        for(unsigned i=1;i<=240;++i)
            assert(poll(8000+i*5,1000+512*i,610,true,false,8000));
        assert(!poll(9205,124392,610,true,false,8000));
        assert(!poll(9210,124904,610,true,false,8000));
        assert(!poll(9605,200000,610,true,false,8000));
        assert(poll(9610,201024,610,true,false,8000));
        for(unsigned d=0;d<2;++d)
            assert(pressure.floor(d,true)<pressure.floor(d,false) &&
                   pressure.floor(d,false)<=hesufs::CanoeGovernor::khz(1,d));
        puts("HES UFS demand: large merged reads, idle expiry, thermal/blank veto, wrap, cooldown OK");
    }
#endif
    B b;
    assert(b.sample(1,warm+1,false,false,false,0,0)==B::Interactive);
    assert(b.sample(2,warm+1,true,true,false,0,0)==B::Interactive);
    assert(b.sample(3,cool-30,false,false,false,0,0)==B::Background);
    assert(b.sample(4,cool,false,false,false,0,0)==B::Cooling);
    for(unsigned i=5;i<=1000;i+=5)assert(b.sample(i,cool-50,true,false,false,0,0)==B::Cooling);
    // A sampling gap prevents premature recovery. A single warm sample
    // likewise invalidates the previous cool interval.
    assert(b.sample(1030,cool-51,true,false,false,0,0)==B::Cooling);
    for(unsigned i=1035;i<2030;i+=5)assert(b.sample(i,cool-50,true,false,false,0,0)==B::Cooling);
    assert(b.sample(2030,cool-49,true,false,false,0,0)==B::Cooling);
    for(unsigned i=2035;i<3035;i+=5)assert(b.sample(i,cool-50,true,false,false,0,0)==B::Cooling);
    assert(b.sample(3035,cool-50,true,false,false,0,0)==B::Background);
    assert(b.sample(3036,-1000,true,false,false,0,0)==B::Cooling);
    assert(b.sample(4000,cool+5,true,false,true,0,0)==B::Interactive);
    assert(b.sample(4259,cool+5,true,false,false,4000,0)==B::Interactive);
    assert(b.sample(4260,cool+5,true,false,false,4000,3999)==B::Cooling);
    assert(b.sample(4261,cool+5,true,false,false,4000,4262)==B::Cooling);
    assert(b.sample(4262,cool+5,true,false,false,4000,4013)==B::RecentUI);
    assert(b.sample(4263,cool+5,true,false,false,4000,4013)==B::Cooling);
    assert(b.sample(7999,cool+5,true,false,false,4000,7999)==B::RecentUI);
    assert(b.sample(8000,cool+5,true,false,false,4000,8000)==B::Cooling);
    assert(b.sample(8001,cool+5,true,false,false,8002,8001)==B::Cooling);
    for(unsigned d=0;d<2;d++){
        for(unsigned f=0;f<=4608000;f+=12000){
            assert(B::clamp(B::Interactive,d,f)==f && !B::clamp(B::Cooling,d,f));
            auto ui=B::clamp(B::RecentUI,d,f);
            auto bg=B::clamp(B::Background,d,f);
            assert(ui<=f && bg<=ui && bg<=(d?2200000u:2000000u));
#ifdef HES_PERF
            assert(B::clamp(B::Compute,d,f)==f);
#endif
        }
    }
#ifdef HES_PERF
    // 400 ms of measured utilization unlocks the full-cap compute band;
    // cooling, sensor loss and interactive input still take precedence.
    B comp;
    assert(comp.sample(1000,cool-30,true,false,false,0,0,true)==B::Background);
    for(unsigned i=1005;i<=1400;i+=5)
        assert(comp.sample(i,cool-30,true,false,false,0,0,true)==(i<1400?B::Background:B::Compute));
    assert(comp.computing);
    assert(comp.sample(1405,cool,true,false,false,0,0,true)==B::Cooling && !comp.computing);
    for(unsigned i=1410;i<=2410;i+=5)comp.sample(i,cool-50,true,false,false,0,0);
    assert(comp.sample(2415,cool-30,true,false,false,0,0,true)==B::Background);
    for(unsigned i=2420;i<=2820;i+=5)comp.sample(i,cool-30,true,false,false,0,0,true);
    assert(comp.computing);
    assert(comp.sample(2825,cool-30,true,false,false,2825,0,true)==B::Interactive);
    // The governor reaches the live cap under sustained compute, and never
    // above it or above the warm floor when sensors report heat.
    assert(hesufs::CanoeGovernor::floor(0,3628800u,false,true,false,false,false,false,true)>=3400000u);
    assert(hesufs::CanoeGovernor::floor(1,4396800u,false,true,false,false,false,false,true)>=4200000u);
    assert(hesufs::CanoeGovernor::floor(1,4396800u,false,true,false,false,false,true,true)<=
           hesufs::CanoeGovernor::khz(1,1));
#endif
    auto &w=hesPerf;
    unsigned ticks[8][4]{};
    for(unsigned i=0;i<8;i++)hes_processors[i]=ticks[i];
    auto step=[&](unsigned commands=0){
        canoeIO.submittedCommands+=commands;
        if(!nextMs)w.kick();
        assert(nextMs);nowMs+=nextMs;nextMs=0;w.task(&w,nullptr);
    };
    thermal[40]=(1u<<21)|590;
    locked=false;w.start();step();
    assert(tables==1 && fw.level[0]==6 && fw.level[1]==5);
    while(nowMs<w.bootEnd)step();
    assert(fw.level[0]==2 && fw.level[1]==2);
    step(150);assert(fw.level[0]==6 && fw.level[1]==5);
#ifdef HES_IDLE_POWER
#ifdef HES_MOTION_GPU
    {
        HesPerfWorker gpu{};
        gpu.budget.desktop=true;
        for(unsigned i=0;i<12;i++)thermal[40+i]=(1u<<21)|590;
        const auto pressed=nowMs;
#ifdef HES_UI_MEMLAT
        {
            HesPerfWorker first{};
            first.budget.desktop=true;
            auto touch=[&](unsigned ms,unsigned at,int cpu=590){
                return first.uiBandwidth(2,pressed+ms,pressed+at,cpu,false);
            };
            // No latches. A single isolated down may raise DDR after
            // three valid temperature samples, never the GPU clock.
            assert(touch(1,0)==2 && touch(6,0)==2 && touch(11,0)==5);
            assert(touch(31,29)==5 && touch(32,31)==2);
            assert(touch(190,190)==2 && !first.bandwidth.firstInput);
            assert(touch(350,350)==2 && touch(355,350)==2 && touch(360,350)==5);
            assert(touch(361,350,cool)==2 && touch(362,350)==2);
            thermal[51]=0;
            assert(touch(510,510)==2 && touch(515,510)==2 && touch(520,510)==2);
            thermal[51]=(1u<<21)|590;
            assert(!first.motion.until && !first.motionHigh && first.earlySamples==3);
            const auto queued=nextMs;
            first.task=w.task;first.ready=1;first.scheduled=1;
            nowMs=pressed+1000;nextMs=5;
            first.hint(true,0);first.touchPhase(0,1);
            assert(nextMs==1 && first.tapDown==nowMs && !first.tapUp);
            nextMs=5;nowMs+=80;
            first.touchPhase(1,0);
            assert(!first.tapDown && first.tapUp==nowMs && nextMs==1);
            assert(first.tapBase[0]==80 && first.tapBase[1]==canoeIO.submittedCommands);
            first.publishPolicy(nowMs,580,false,2);
            assert((first.tapPolicy&2047)==580 && ((first.tapPolicy>>44)&7)==2);
            assert(touch(1080,1000)==2 && touch(1085,1000)==2 && touch(1090,1000)==5);
            assert(touch(1111,1000)==5 && touch(1112,1000)==2);
            assert(!first.motion.until && !first.motionHigh);
            first.touchPhase(1,0);assert(!first.tapUp);
            for(unsigned bad=0;bad<7;bad++){
                nowMs+=500;
                first.hint(true,0);first.touchPhase(0,1);
                nextMs=5;
                if(bad==0)first.touchPhase(1,1);
                if(bad==1)first.touchPhase(1,2);
                if(bad==2)nowMs+=260;
                if(bad==3)hes_panel_blanked=1;
                if(bad==4)hes_panel_dark=1;
                if(bad==5)storageFail=1;
                if(bad==6)++first.lastInput.until;
                nowMs+=10;
                first.touchPhase(1,0);
                assert(!first.tapUp && nextMs==5);
                hes_panel_blanked=hes_panel_dark=storageFail=0;
            }
            nowMs=pressed;nextMs=queued;
        }
#endif
        auto vote=[&](unsigned ms,int cpu=590,unsigned mode=2){
            return gpu.uiBandwidth(mode,pressed+ms,pressed,cpu,false);
        };
        ++hes_dpu_counts[4];assert(vote(1)==2);
        auto scroll=[&](unsigned d,unsigned ms,bool cooling=false,bool reserved=false,
                        unsigned request=3000000u){
            return gpu.bandwidth.scrollFloor(d,request,pressed+ms,pressed,cooling,reserved);
        };
        assert(scroll(0,2)==3000000);
        ++hes_dpu_counts[4];xo=10000;
#ifdef HES_UI_MEMLAT
        assert(vote(14)==2 && vote(19)==5 && vote(24)==5);
#else
        assert(vote(14)==2 && vote(19)==2 && vote(24)==5);
#endif
        assert(scroll(0,24)==2200000 && scroll(1,24)==3000000);
        assert(scroll(0,24,true)==2200000 && scroll(1,24,true)==2668800);
        assert(scroll(0,24,true,true)==3000000 && scroll(1,24,true,true)==3000000);
        assert(!scroll(0,24,false,false,0) && scroll(1,24,true,false,2112000)==2112000);
        assert(scroll(0,69)==2200000 && scroll(0,70)==3000000);
        assert(scroll(0,13)==3000000 && scroll(0,260)==3000000);
        xo+=60000;assert(vote(29)==6 && gpu.motionHigh==1);
        assert(vote(34)==6);
        // Expire after 32 ms, even if a new frame was latched.
        ++hes_dpu_counts[4];assert(vote(49)==6 && vote(61)==5);
        xo+=67000;assert(vote(66)==6 && vote(67,cool)==5);
        xo+=74000;assert(vote(72)==5);
        xo+=74000;assert(vote(77)==6);
        thermal[51]=0;assert(vote(82)==2 && !gpu.motion.until);
        thermal[51]=(1u<<21)|650;assert(vote(87)==2 && vote(92)==2 && vote(97)==5);
        thermal[51]=(1u<<21)|590;++hes_dpu_counts[4];
        assert(vote(102)==5);xo+=72000;assert(vote(107)==6);
        xo=1;assert(vote(112)==5);xo+=72000;assert(vote(117)==6);
        xo=0;assert(vote(122)==5);
        xo=50000;assert(vote(127)==5);xo+=67000;assert(vote(132)==6);
        assert(vote(138,590,1)==4 && !gpu.motion.until);
        assert(vote(139,590,0)==0 && vote(270)==2);
        assert(gpu.motion.until==0 && gpu.motionDie==590);
        // A fresh GPU-bound sequence can continue after the touch
        // expires. Never import busy time across a sampling gap.
        hes_gpu_frame_stamp=pressed+300;
        ++hes_dpu_counts[4];assert(vote(300,590,1)==1);
        ++hes_dpu_counts[4];assert(vote(327,590,1)==1);
        assert(vote(332,590,1)==1 && vote(337,590,1)==5);
        xo+=65000;assert(vote(342,590,1)==6 && gpu.tailHigh==1);
        gpu.budget.cooling=true;assert(vote(343,590,1)==4 && !gpu.motion.until);
        gpu.budget.cooling=false;
        assert(vote(345,590,1)==5);xo+=60000;assert(vote(350,590,1)==6);
        assert(vote(351,cool,1)==4 && !gpu.motion.until);
        ++hes_dpu_counts[4];assert(vote(375,590,1)==5);
        xo+=72000;assert(vote(380,590,1)==5 && !gpu.bandwidth.scrolling(pressed+380));
        ++hes_dpu_counts[4];assert(vote(385,590,1)==5);
        xo+=72000;assert(vote(390,590,1)==6);
        assert(vote(396,590,1)==1 && !gpu.motion.until);
        hes_gpu_frame_stamp=0;
        // Two qualifying jobs plus 40% XO0. No three-frame late streak,
        // and the touch has ended, but latches are still arriving.
        costStamp=pressed+410;
        ++hes_dpu_counts[4];assert(vote(411,590,1)==1);
        ++hes_dpu_counts[4];assert(vote(416,590,1)==1);
        assert(vote(421,590,1)==1); // require three complete TSENS5 scans
        assert(vote(426,590,1)==5);
        xo+=38400;assert(vote(431,590,1)==5);
        xo+=38400;assert(vote(436,590,1)==6 && gpu.costSamples>=3);
        gpu.budget.cooling=true;
        assert(vote(438,590,1)==1 && !gpu.motion.until);
        gpu.budget.cooling=false;
        ++hes_dpu_counts[4];assert(vote(440,590,1)==1);
        ++hes_dpu_counts[4];assert(vote(445,590,1)==1);
        assert(vote(449,590,1)==1 && vote(453,590,1)==5);
        assert(vote(455,590,1)==1 && !gpu.motion.until);
#ifdef HES_UI_MEMLAT
        {
            {
                const auto ticksBefore=xo,stampBefore=costStamp;
                auto countBefore=hes_dpu_counts[4];
                HesPerfWorker mid{};
                mid.budget.desktop=mid.budget.cooling=true;
                auto heavy=[&](unsigned ms,int cpu=669,int die=589,bool cost=true){
                    for(unsigned i=0;i<12;++i)thermal[40+i]=(1u<<21)|590;
                    thermal[51]=(1u<<21)|die;
                    xo+=78000; ++hes_dpu_counts[4];
                    costStamp=cost ? pressed+ms-1 : 0;
                    return mid.uiBandwidth(2,pressed+ms,pressed,cpu,false);
                };
                for(unsigned t=5;t<=25;t+=5)assert(heavy(t,670,589,false)!=7);
                assert(heavy(30)!=7 && heavy(35)==7);
                assert(heavy(40,700)!=7 && heavy(45)!=7 && heavy(50)==7);
                assert(heavy(55,669,cool-30)!=7);
                assert(heavy(60)!=7 && heavy(65)==7);
                storageFail=1;assert(heavy(70)!=7);storageFail=0;
                hes_panel_blanked=1;assert(heavy(75)!=7);hes_panel_blanked=0;
                hes_panel_dark=1;assert(heavy(80)!=7);hes_panel_dark=0;
                assert(heavy(85)!=7 && heavy(90)!=7);
                assert(heavy(95)!=7 && heavy(100)!=7 && heavy(105)==7);
                assert(heavy(110,669,590,false)!=7);
                assert(heavy(115)!=7 && heavy(120)==7);
                mid.warm=true;assert(heavy(125)!=7);mid.warm=false;
                assert(heavy(420)!=7);
                xo=ticksBefore;costStamp=stampBefore;hes_dpu_counts[4]=countBefore;
                for(unsigned i=0;i<12;++i)thermal[40+i]=(1u<<21)|590;
            }
            auto &c=gpu.bandwidth.compositor;
            assert(!c.bound(100,100,99,3,true));
            assert(!c.bound(108,105,103,4,true));
            assert(!c.bound(112,105,103,4,true));
            assert(c.bound(120,119,115,5,true));
            assert(c.trim(0,2496000)==1996800 && c.trim(1,2668800)==2112000);
            assert(c.trim(1,1747200)==1747200 && !c.trim(0,0));
            assert(c.trimPrime(500,0,450) && c.trimPrime(500,320,450));
            assert(!c.trimPrime(500,321,488) && c.trimPrime(500,321,489));
            assert(!c.trimPrime(500,500,499) && c.trimPrime(500,500,500));
            // Hot samples clear GPU voting, never the passive CPU pair.
            assert(!gpu.bandwidth.requested(1,125,123,5,warm,true,false,false,true));
            assert(!gpu.bandwidth.moving && c.bound(125,123,115,5,true));
            assert(c.bound(146,144,115,6,true));
            assert(!c.bound(160,144,115,7,true)); // stale completion
            assert(!c.bound(170,169,171,8,true)); // future stamp
            assert(!c.bound(180,179,178,9,false)); // launch or blank
            assert(!c.bound(185,179,178,9,true));
            assert(!c.bound(190,179,178,10,true));
            assert(c.bound(200,179,178,11,true));
            assert(!c.bound(226,190,210,12,true)); // worker gap
            assert(!c.bound(240,190,221,13,true));
            assert(!c.bound(250,190,230,0,true)); // reset
            assert(!c.bound(270,190,268,1,true));
            assert(!c.bound(275,190,268,1,true));
            assert(!c.bound(295,190,268,1,true));
            assert(!c.bound(316,190,289,2,true)); // no pair in 45 ms
            assert(!c.bound(320,60,310,3,true)); // touch expired
            assert(!c.bound(325,0,315,4,true));
        }
        // The worker only queues CPUCP. Run the real protocol on the
        // mock TX transport independently of the input sampling path.
        {
            using namespace hesmem;
            const auto save=nextMs;
            auto run=[](){runML(nullptr,nullptr);};
            assert(!untilML && !state.serial);
            run();assert(!state.serial);
            const auto first=nowMs;
            auto drag=[&](unsigned t){
                nowMs=first+t;
                return gpu.uiBandwidth(2,nowMs,nowMs,590,false);
            };
            costStamp=first+507;
            ++hes_dpu_counts[4];assert(drag(500)==2);
            ++hes_dpu_counts[4];assert(drag(510)==2);
            assert(drag(515)==5);
            xo+=38400;assert(drag(520)==5 && !untilML);
            xo+=38400;assert(drag(525)==6 && untilML==nowMs+120);
            assert(worker && mlQueued && !state.serial);
            run();assert(state.running && state.mode==1 && reads==11 && highMask==2047 && nextMs==120);
            const auto seq=state.serial;
            nowMs+=30;sample(true,true);
            nowMs+=90;run();assert(nextMs==30 && state.serial==seq);
            nowMs+=30;run();assert(!state.mode && !highMask);
            sample(true,true);run();assert(state.mode==1);
            hes_panel_blanked=1;run();assert(!state.mode && !highMask);
            assert(drag(685)==2 && !untilML);
            hes_panel_blanked=0;sample(true,true);run();assert(state.mode==1);
            thermal[51]=0;
            ++hes_dpu_counts[4];drag(690);run();assert(!untilML && !highMask);
            thermal[51]=(1u<<21)|590;
            sample(true,true);run();assert(state.mode==1);
            storageFail=1;run();assert(!state.mode && !highMask);
            storageFail=0;sample(false,false);
            // The firmware applies the fifth floor but loses its reply.
            // Include it in rollback, and never request high again.
            loseAt=state.serial+5;
            sample(true,true);run();
            assert(!state.mode && !highMask && failed && state.serial==loseAt+5);
            const auto stop=state.serial;
            sample(true,true);run();assert(stop==state.serial);
            nextMs=save;nowMs=first;
            puts("HES MEMLAT scroll, timeouts, blank, thermal, storage and rollback OK");
        }
#endif
        costStamp=pressed+510;
        assert(vote(456,590,1)==1);
        assert(vote(517,cool,1)==1);
        costStamp=pressed+778;
        assert(vote(780,590,1)==1);
        costStamp=0;
        // A producer must not accept a stale offer, accept twice or
        // leave the high level cached when worker policy changed back.
        const auto savedTime=nowMs;
        const auto savedCalls=calls;
        const auto savedLevel=level;
        const auto savedMode=w.gpuMode;
        const bool savedLock=locked;
        assert(!w.gpuPending);
        locked=true;level=w.gpuMode=0;
        w.gpu(6);assert(w.gpuPending && hes_gpu_take_motion()==6 && !hes_gpu_take_motion());
        level=6;locked=false;w.gpu(0);
        assert(!w.gpuPending && level==0);
        locked=true;w.gpu(6);nowMs+=5;assert(!hes_gpu_take_motion());
        w.gpu(6);hes_panel_dark=1;assert(!hes_gpu_take_motion());hes_panel_dark=0;
        w.gpu(6);hes_panel_blanked=1;assert(!hes_gpu_take_motion());hes_panel_blanked=0;
        w.gpu(6);storageFail=1;assert(!hes_gpu_take_motion());storageFail=0;
        w.gpu(6);w.gpu(0);assert(!hes_gpu_take_motion());
#ifdef HES_UI_MEMLAT
        const auto savedInput=w.lastInput.until;
        nowMs+=1000;
        const auto handoffs=w.uiTakes;
        level=2;w.gpu(7);assert(hes_gpu_take_motion()==7 && !hes_gpu_take_motion());
        level=6;w.gpu(7);assert(!hes_gpu_take_motion());
        level=7;w.gpu(7);assert(!hes_gpu_take_motion());
        level=1;w.gpu(7);nowMs+=5;assert(!hes_gpu_take_motion());
        w.lastInput.until=0;
        w.gpu(2);assert(!hes_gpu_take_motion());
        w.lastInput.until=nowMs;
        level=1;
        w.gpu(5);assert(w.gpuPending && hes_gpu_take_motion()==5 && !hes_gpu_take_motion());
        w.gpu(2);++nowMs;assert(hes_gpu_take_motion()==2 && !hes_gpu_take_motion());
        w.gpu(2);w.gpu(5);assert(hes_gpu_take_motion()==5 && w.uiTakes==handoffs+3);
        w.gpu(2);level=6;assert(!hes_gpu_take_motion());
        w.gpu(2);assert(!w.motionOffer);
        level=2;w.gpu(5);assert(!w.motionOffer);
        level=1;
        w.gpu(5);nowMs+=5;assert(!hes_gpu_take_motion());
        w.gpu(2);w.gpu(1);assert(!hes_gpu_take_motion());
        w.gpu(2);hes_panel_dark=1;assert(!hes_gpu_take_motion());hes_panel_dark=0;
        w.gpu(5);storageFail=1;assert(!hes_gpu_take_motion());storageFail=0;
        w.gpu(5);hes_panel_blanked=1;assert(!hes_gpu_take_motion());hes_panel_blanked=0;
        w.lastInput.until=nowMs-259;
        w.gpu(5);++nowMs;assert(!hes_gpu_take_motion());
        w.gpu(2);assert(!w.motionOffer);
        assert(!w.offerEligible(2,0x10007) && !w.offerEligible(1,3));
        assert(!w.offerEligible(5,0x50b) && w.offerEligible(5,0x507));
        assert(w.uiTakes==handoffs+3);
        w.lastInput.until=savedInput;w.uiTakes=handoffs;
#endif
        locked=false;w.gpu(savedMode);level=savedLevel;calls=savedCalls;locked=savedLock;
        nowMs=savedTime;w.motionTakes=0;
        for(unsigned i=1;i<12;i++)thermal[40+i]=0;
        hes_dpu_counts[4]=0;
        puts("HES motion: real XO0 deltas, bounded hold, CPU and TSENS5 cutoff, counter restart OK");
    }
#endif
    // A boot reservation and pre-Dock panel changes cannot lower an OPP.
    hes_display_quiet(true);step();
    assert(!w.restMask && fw.level[0]==2 && fw.level[1]==2);
    hes_dock_snapshot[0]=530;w.wsReady=1;step();
    assert(w.restMask==3 && fw.level[0]==1 && fw.level[1]==1);
    assert(w.perf.cpu[0].lowered && w.perf.cpu[1].lowered && !nextMs);
#ifdef HES_C4
    assert(retention);
#endif
    const auto lowWrites=w.perf.changes;
    for(unsigned i=0;i<79;++i){
        ++nowMs;canoeIO.submittedCommands+=3;
        HES_PDP_READ_ACTIVITY();assert(!nextMs);
    }
    ++nowMs;HES_PDP_READ_ACTIVITY();assert(nextMs==5);step();
    assert(!nextMs && w.perf.changes==lowWrites && !w.policy.boosted);
    // No idle period may hold up a touch, even when the GPU is idle.
    hes_cpu_hint(true,0);assert(nextMs==1);
#ifdef HES_C4
    assert(!retention);
#endif
    step();
    assert(!w.restMask && fw.level[0]>2 && fw.level[1]>2);
    hes_display_quiet(false);
    for(unsigned i=0;i<500;++i)step();
    assert(!w.restMask && !nextMs && fw.level[0]==2 && fw.level[1]==2);
    hes_display_quiet(true);step();
    assert(w.restMask==3 && !nextMs && fw.level[0]==1 && fw.level[1]==1);
    hes_gpu_retired();step();
#ifdef HES_C4
    assert(w.steady() && w.quiet() && w.idleAfterRetire==0 && nextMs==1);
    step();assert(w.gpuMode==3 && !nextMs && retention);
#else
    assert(w.steady() && !w.quiet());
#endif
    hes_display_quiet(false);assert(nextMs==1);step();
#ifdef HES_C4
    assert(!retention);
#endif
    assert(!w.restMask && fw.level[0]==2 && fw.level[1]==2);
    // A thermal veto prevents re-entry or a boost. A new firmware request
    // for one cluster is never overwritten by the display idle path.
    thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT+5;hes_display_quiet(true);step();
    assert(!w.restMask && fw.level[0]==2 && fw.level[1]==2);
    thermal[40]=(1u<<21)|590;
    nowMs+=1200;step();assert(fw.level[1]==1);
    fw.level[1]=3;
    hes_display_quiet(false);step();
    assert(fw.level[0]==2 && fw.level[1]==3 && w.perf.cpu[1].foreign);
    hes_display_quiet(true);step();
    assert(fw.level[0]==1 && fw.level[1]==3 && !w.perf.cpu[1].lowered);
    puts("HES verified panel idle, sparse storage checks, immediate touch, thermal and CPUCP handoff OK");
    return 0;
#endif
#if defined(HES_FRAME_VOTE) && !defined(HES_FRAME_BW)
    // A pressure marker cannot raise an idle, startup or unowned vote.
    hes_gpu_frame_stamp=nowMs;
    step();assert(!level);
    w.wsReady=1;
    step();assert(!level);
    hes_cpu_hint(false,35);step();assert(level==1 && !hes_gpu_frame_samples);
    hes_dock_snapshot[0]=530;
    const unsigned changes=w.perf.changes;
    locked=true;
    step();assert(level==1 && w.gpuPending && hes_gpu_frame_samples==1);
    locked=false;
    step();assert(level==2 && !w.gpuPending && hes_gpu_frame_samples==2);
#ifdef HES_SYNC_PAIR
    assert(hes_sync_pair_sample==nowMs);
#endif
    assert(w.perf.changes==changes);
    hes_panel_dark=1;step();assert(level==1);
#ifdef HES_SYNC_PAIR
    assert(!hes_sync_pair_sample);
#endif
    hes_panel_dark=0;
    hes_gpu_frame_stamp=nowMs+100;step();assert(level==1);
    hes_gpu_frame_stamp=nowMs+nextMs-95;step();assert(level==2);
    hes_gpu_frame_stamp=nowMs+nextMs-96;step();assert(level==1);
    hes_gpu_frame_stamp=nowMs;step();assert(level==2);
    hes_gpu_panel_wake(false);step();assert(!hes_gpu_frame_stamp && level==1);
    hes_gpu_frame_stamp=nowMs;
    storageFail=1;step();assert(!level);
#ifdef HES_SYNC_PAIR
    assert(!hes_sync_pair_sample);
#endif
    storageFail=0;step();assert(level==2);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;step();assert(level==1 && w.budget.cooling);
#ifdef HES_SYNC_PAIR
    assert(!hes_sync_pair_sample);
#endif
    thermal[40]=(1u<<21)|590;step();assert(level==1);
    for(unsigned i=0;i<202;++i)step();
    assert(!level && !w.budget.cooling);
    hes_gpu_frame_stamp=nowMs;step();assert(!level);
    puts("HES 96 ms GPU frame vote, busy HFI, desktop, dark, temperature and storage interlocks OK");
    return 0;
#endif
    hes_dock_snapshot[0]=530;
    step(150);assert(fw.level[0]==4 && fw.level[1]==4);
    hes_dock_snapshot[0]=0;
    unsigned count=w.perf.changes;
    for(unsigned n=0;n<2050;n++){hesObserveReadClass();step(150);}
    assert(w.perf.changes==count && reports && !observations);
    // One saturated logical CPU must no longer lift the six-CPU domain to the top.
    for(unsigned n=0;n<80;n++){
        if(!(n%20))for(unsigned i=0;i<8;i++)ticks[i][i==3?0:2]+=10;
        step(10);
    }
    assert(w.demand.clusters==1 && fw.level[0]==4 && fw.level[1]==2);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_COOL;step(150);
    assert(!w.stats[2] && fw.level[0]==2 && fw.level[1]==2);
    hes_cpu_hint(true,0);step();
    assert(fw.level[0]==6 && fw.level[1]==5);
    for(unsigned i=0;i<=10;i++){
        mockClass=i;
        auto saved=w.uiRead.until;
        hesObserveReadClass();
        assert(w.uiRead.until==((i==7 || i==9)?nowMs:saved));
        step();
    }
    // No matching launch yet. The submitter class cannot wake the worker,
    // and low-priority reads cannot extend the short foreground allowance.
    for(unsigned i=0;i<105;i++)step();
    assert(!launchCount && w.budget.cooling);
    step(150);assert(fw.level[0]==2 && fw.level[1]==2);
    mockClass=7;hesObserveReadClass();step(150);
    assert(fw.level[0]==4 && fw.level[1]==5);
    mockClass=4;
    for(unsigned n=0;n<49;n++){hesObserveReadClass();step(150);}
    assert(fw.level[0]==2 && fw.level[1]==2);
    mockClass=9;
    for(unsigned n=0;n<670;n++){hesObserveReadClass();step(150);}
    assert(fw.level[0]==2 && fw.level[1]==2);
    auto reads=observations;hesObserveReadClass();assert(reads==observations);
    hes_cpu_hint(true,0);step();step(150);
#ifdef HES_BALDUR_DESKTOP
    assert(!launchCount && !w.launchUntil && !w.readUntil && !w.readRetry);
    hes_foreground_exec_tick=nowMs;step();
    assert(execVotes==1 && fw.level[0]==6 && fw.level[1]==6);
    hes_foreground_exec_tick=0;
#else
    assert(launchCount==1 && fw.level[0]==6 && fw.level[1]==6);
#endif
    thermal[40]=(1u<<21)|hesufs::HES_THERM_WARM+5;step(150);
    assert(w.warm && fw.level[0]==4 && fw.level[1]==5);
    thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT;step(150);
    assert(!w.launchUntil && !w.stats[2] && fw.level[0]==2 && fw.level[1]==2);
    thermal[40]=(1u<<21)|590;
    for(unsigned n=0;n<205;n++)step(150);
    assert(!w.budget.cooling && fw.level[0]==4 && fw.level[1]==4);
    storageFail=1;step(150);assert(fw.level[0]==2 && fw.level[1]==2);
    storageFail=0;step(150);fw.level[1]=3;
    thermal[40]=~0u;step(150);
    assert(!w.stats[2] && fw.level[0]==2 && fw.level[1]==3 && !w.perf.cpu[1].owned);
    assert(tables==1 && !w.perf.error);
    {
        // QxiaAZ: power and volume controls, scrolling and other input can
        // coincide with 96+ unrelated reads. A real exec may follow.
        const auto saved=nowMs;
        const unsigned starts=launchCount,confirmed=execVotes;
        HesPerfWorker probe{};
        probe.budget.desktop=true;
        probe.demand.clusters=3;
        const unsigned inputs[]={133345,137395,304236,308379,317592,323696,329952};
        const unsigned times[]={133730,137561,304440,308634,317744,324143,330237};
        for(unsigned k=0;k<7;++k){
            probe.lastInput.extend(nowMs=inputs[k]);
            assert(!probe.launchVote(nowMs,1000,745,true,false));
            probe.uiRead.extend(nowMs=times[k]);
            assert(!probe.launchVote(nowMs,1096,730,true,false));
            assert(!probe.launchUntil && !probe.retryAfter && !probe.pendingInput);
        }
        assert(starts==launchCount);
        hes_foreground_exec_tick=++nowMs;
        assert(probe.launchVote(nowMs,1100,warm,true,false));
#ifdef HES_BALDUR_DESKTOP
        assert(execVotes==confirmed+1 && probe.launchUntil==nowMs+400 && probe.retryAfter==nowMs+3200);
#else
        assert(execVotes==confirmed+1 && probe.launchUntil==nowMs+1600 && probe.retryAfter==nowMs+3200);
#endif
        assert(!probe.launchVote(++nowMs,1100,800,false,false) && !probe.launchUntil);
        hes_foreground_exec_tick=0;
#ifdef HES_BALDUR_DESKTOP
        // 3QRG5S. A WebKit read burst delayed System Settings by 311 ms.
        HesPerfWorker ui{};
        ui.budget.desktop=true;
        ui.demand.clusters=3;
        ui.lastInput.extend(nowMs=716580);
        assert(!ui.launchVote(nowMs,0,540,true,false));
        assert(ui.launchVote(nowMs=716763,98,580,true,false));
        assert(ui.readUntil==717023 && !ui.retryAfter && !ui.launchUntil);
        assert(ui.launchVote(nowMs=717022,99,cool-30,true,false));
        assert(!ui.launchVote(nowMs=717023,100,cool-30,true,false));
        ui.lastInput.extend(nowMs=719574);
        assert(!ui.launchVote(nowMs,120,605,true,false));
        hes_foreground_exec_tick=719657;
        ui.lastInput.extend(nowMs=719658);
        assert(ui.launchVote(nowMs,220,615,true,false));
        assert(execVotes==confirmed+2 && ui.launchUntil==nowMs+1600 && !ui.readUntil);
        assert(ui.launchVote(nowMs=719700,220,cool,true,false) && ui.launchUntil==720058);
        assert(ui.launchVote(nowMs=720057,220,595,true,false));
        assert(!ui.launchVote(nowMs=720058,220,595,true,false));
        hes_foreground_exec_tick=0;
        ui.lastInput.extend(nowMs=723464);
        assert(!ui.launchVote(nowMs,250,600,true,false));
        assert(ui.launchVote(nowMs=723642,352,cool-30,true,false));
        assert(!ui.launchVote(++nowMs,353,cool,true,false) && !ui.readUntil);
        assert(!ui.launchVote(++nowMs,354,580,true,false));
#endif
        nowMs=saved;
    }
#ifdef HES_BALDUR_DESKTOP
    thermal[40]=(1u<<21)|590;
    for(unsigned i=0;i<240;i++)step();
    assert(!w.policy.hot && !w.warm && !level);
    w.wsReady=1;
    locked=true;hes_cpu_hint(true,0);step();
    assert(!level && w.gpuPending && w.retryAtRetire && nextMs==5);
    const unsigned oldCalls=calls;
    hes_gpu_retired();hes_gpu_retired();
    assert(!w.retryAtRetire && calls==oldCalls && nextMs==1);
    assert(hes_retire_votes[0]==2 && hes_retire_votes[4]==1);
    locked=false;step();
    assert(!w.gpuPending && level==2);
    hes_gpu_retired();assert(nextMs==5 && hes_retire_votes[2]==1);
    locked=true;thermal[40]=(1u<<21)|hesufs::HES_THERM_WARM+1;step();
    assert(w.retryAtRetire && level==2);
    hes_gpu_retired();
    assert(nextMs==1 && hes_retire_votes[4]==2);
    // A hot sample after the callback must override the stale request.
    locked=false;thermal[40]=(1u<<21)|hesufs::HES_THERM_HOT+1;step();
    assert(!level && !w.gpuPending && !w.retryAtRetire);
    hes_gpu_retired();assert(hes_retire_votes[4]==2);
    // Reproduce a single short I/O burst on the verified quiet panel.
    thermal[40]=(1u<<21)|585;
    for(unsigned i=0;i<1200;++i)step();
    assert(!nextMs && !w.policy.hot && !w.budget.cooling && !w.quiet());
    hes_display_quiet(true);
    assert(nextMs==1);
    step();
    assert(!nextMs && level==3 && !w.gpuPending);
    step(8);
    assert(w.watchUntil==nowMs+220 && level==3);
    unsigned samples=0;
    while(nextMs && samples<50){step();++samples;}
    assert(samples==44 && !nextMs);
    hes_gpu_retired();
    assert(nextMs==1 && !w.quiet());
    step();
    assert(!level && !nextMs);
    locked=true;
    hes_display_quiet(true);step();
    assert(!level && !w.quiet() && !w.gpuPending && !w.retryAtRetire);
    if(nextMs)step();
    assert(!nextMs);
    locked=false;
    hes_display_quiet(true);step();assert(level==3);
    hes_cpu_hint(true,0);step();
    assert(level==2 && !w.quiet() && w.watchUntil==nowMs+2000);
    hes_display_quiet(true);step(8);
    assert(w.watchUntil==nowMs+2000 && level==2);
    hes_display_quiet(false);
    for(unsigned i=0;i<500;++i)step();
    assert(!nextMs && !level);
    hes_display_quiet(true);step(8);
    assert(w.watchUntil==nowMs+2000); // within 4 s of input
    hes_display_quiet(false);step();
    assert(!level);
#ifdef HES_EDGE_INPUT
    HesPerfWorker edge{};
    edge.budget.desktop=true;
    assert(edge.budget.edgeFloor(B::Interactive,0,2900000,false,false,false,false)==2200000);
    assert(edge.budget.edgeFloor(B::Interactive,1,3100000,false,false,false,false)==3100000);
    assert(edge.budget.edgeFloor(B::Interactive,0,2900000,true,false,false,false)==2900000);
    assert(edge.budget.edgeFloor(B::Interactive,0,2900000,false,true,false,false)==2900000);
    assert(edge.budget.edgeFloor(B::Interactive,0,2900000,false,false,true,false)==2900000);
    for(unsigned d=0;d<2;d++){
        assert(!edge.budget.edgeFloor(B::Background,d,2100000,false,false,false,true));
        assert(!edge.budget.edgeFloor(B::Cooling,d,2900000,true,false,false,false));
        assert(!edge.budget.edgeFloor(B::Interactive,d,0,false,false,false,false));
    }
    edge.lastInput.extend(nowMs);
    // The normal input window is over when the foreground exec starts.
    auto tap=nowMs;
    edge.updateEdge(nowMs+=200,tap,600,true,false);
    assert(!hes_edge_input_until);
    hes_foreground_exec_tick=nowMs;
    assert(edge.launchVote(nowMs+=3,121,600,true,false));
    edge.updateEdge(nowMs,tap,600,true,false);
    assert(hes_edge_input_until==tap+296);
    edge.updateEdge(nowMs+=92,tap,600,true,false);
    assert(hes_edge_input_until==tap+296);
    edge.updateEdge(++nowMs,tap,600,true,false);
    assert(!hes_edge_input_until);
    edge.updateEdge(nowMs,nowMs,cool,true,false);
    assert(!hes_edge_input_until);
    for(mockCpu=-1;mockCpu<=8;++mockCpu){edge.submitted(true);edge.submitted(false);}
    assert(edge.submittedOn[0]==6 && edge.submittedOn[1]==2 &&
           edge.submittedOn[2]==6 && edge.submittedOn[3]==2);
    edge.reportAt=nowMs;
    edge.reportBudget(nowMs,599,B::Background,false);
    for(auto n:edge.submittedOn)assert(n==0);
#ifdef HES_WS_OVERLAP
    nowMs+=500;
    const auto before=w.lightActivity.until;
    utility=true;
    hes_client_cpu_hint();++nowMs;hes_client_cpu_hint();
    utility=false;
    ++nowMs;hes_client_cpu_hint();
    assert(w.lightActivity.until==before);
    nowMs+=50;hes_ws_cpu_hint();++nowMs;hes_ws_cpu_hint();
    assert(w.lightActivity.until==nowMs+32);
    ++nowMs;hes_ws_cpu_hint();assert(w.lightActivity.until==nowMs+180);
    nowMs+=250;hes_ws_cpu_hint();++hes_dpu_counts[4];
    nowMs+=45;hes_ws_cpu_hint();assert(w.lightActivity.until==nowMs+180);
    nowMs+=250;hes_client_cpu_hint();++nowMs;hes_client_cpu_hint();
    assert(w.lightActivity.until==nowMs+180);
    ++nowMs;hes_ws_cpu_hint();++nowMs;hes_ws_cpu_hint();
    assert(w.lightActivity.until==nowMs+180);
#ifdef HES_BLANK_PACE
    hes_panel_blanked=1;
    nowMs+=500;hes_cpu_hint(true,0);hes_cpu_hint(false,60);hes_ws_cpu_hint();
    assert(!w.lightActivity.active(nowMs) && !w.activity.active(nowMs));
    hes_panel_blanked=0;
#endif
#ifdef HES_FRAME_BW
    w.budget.desktop=true;
    for(unsigned i=0;i<12;i++)thermal[40+i]=(1u<<21)|610;
    const auto press=nowMs;
    auto vote=[&](unsigned delta,int cpu=620,unsigned mode=2){
        return w.uiBandwidth(mode,press+delta,press,cpu,false);
    };
    ++hes_dpu_counts[4];assert(vote(1)==2);
    ++hes_dpu_counts[4];assert(vote(25)==2 && vote(30)==2 && vote(35)==5);
    assert(vote(40,cool-30,1)==4);
    w.warm=w.budget.cooling=false;
    hes_gpu_frame_stamp=press+40;
    assert(vote(41,cool-30,1)==5 && vote(42,cool,1)==4);
    w.budget.cooling=true;assert(vote(43,cool-30,1)==4);w.budget.cooling=false;
    thermal[51]=(1u<<21)|650;assert(vote(44,cool-30,1)==4);
    thermal[51]=(1u<<21)|610;
    assert(vote(45,cool-30,0)==0);
    ++hes_dpu_counts[4];assert(vote(50)==2);
    ++hes_dpu_counts[4];assert(vote(60)==2 && vote(65)==2 && vote(70)==5);
    thermal[51]=0;assert(vote(75)==2);
    thermal[51]=(1u<<21)|740;assert(vote(80)==2);
    thermal[51]=(1u<<21)|710;assert(vote(85)==2 && vote(90)==2 && vote(95)==2);
    thermal[51]=(1u<<21)|700;assert(vote(100)==5);
    assert(vote(101,warm)==2);
    ++hes_dpu_counts[4];assert(vote(110)==2);
    ++hes_dpu_counts[4];assert(vote(130)==2 && vote(135)==2 && vote(140)==5);
    assert(vote(140,cool-30,1)==4); // Stale feedback.
    hes_gpu_frame_stamp=press+150;assert(vote(140,cool-30,1)==4);
    hes_gpu_panel_wake(true);
    assert(!hes_gpu_frame_stamp && !w.panelWake.until);
    hes_panel_dark=1;assert(vote(141)==2);hes_panel_dark=0;
    ++hes_dpu_counts[4];assert(vote(150)==2);
    ++hes_dpu_counts[4];assert(vote(165)==2 && vote(170)==2 && vote(175)==5);
    assert(vote(221)==2 && vote(260)==2);
    // The last input was over 260 ms ago. Only fresh compositor pressure
    // and real motion may carry a light vote through deceleration.
    thermal[51]=(1u<<21)|610;
    hes_gpu_frame_stamp=press+300;
    ++hes_dpu_counts[4];assert(vote(300,cool-30,1)==1);
    ++hes_dpu_counts[4];assert(vote(325,cool-30,1)==1 && vote(330,cool-30,1)==1 && vote(335,cool-30,1)==5);
    ++hes_dpu_counts[4];assert(vote(366,cool-30,1)==5 && vote(396,cool-30,1)==1);
    hes_gpu_frame_stamp=press+775;
    ++hes_dpu_counts[4];assert(vote(775,cool-30,1)==1);
    ++hes_dpu_counts[4];assert(vote(780,cool-30,1)==1 && !w.bandwidth.moving);
    puts("HES two-latch DDR vote, bounded scroll tail and GPU, DDR, CPU temperature guards OK");
#endif
#endif
#endif
#endif
    puts("Desktop CPU budget, 6+2 votes, XNU classes, input deadlines, OPP table, heat and ownership OK");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    file=Path(tmp)/'balanced.cpp'
    file.write_text(mock+prefix+fc_prefix+source+balanced)
    flags=['-DHES_'+s for s in ('CPU_LOAD','ICELAND_DVFS','LAUNCH_IO','EXEC_VOTE','PRIME_FC',
                                'UI_POWER','BALANCED_DVFS')]
    motion=['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP','-DHES_EDGE_INPUT','-DHES_WS_OVERLAP',
            '-DHES_BLANK_PACE','-DHES_FRAME_BW','-DHES_FRAME_VOTE','-DHES_PANEL_WAKE','-DHES_IDLE_POWER','-DHES_C4','-DHES_MOTION_GPU']
    profiles=[]
    if '--ui-memlat' in sys.argv:
        sys.path.insert(0,str(here.parent/'display'))
        import baldur_memlat
        header=Path(tmp)/'memlat.h'
        header.write_text(baldur_memlat.render().split('static inline void barrierML')[0]+r'''
unsigned reads,loseAt,highMask;
static int xferML(void *,uint32_t seq,uint32_t h,const uint32_t *req,uint32_t n,
                  uint32_t *rx,uint32_t *count){
    const unsigned cmd=h&255;
    assert(((h>>10)&255)==128 && (h>>18)==(seq&1023));
    rx[0]=0;*count=1;
    if(!cmd){assert(!n);*count=2;rx[1]=65536;return 0;}
    assert(n>=4 && req[1]==0x4d4c4154 && req[2]==0x4d45);
    if(req[3]==33 || req[3]==35){
        assert(n==7);
        const unsigned g=req[4]==3?2:req[4];
        assert(g<3 && req[5]<base[g+1]-base[g]);
        unsigned bit=1u<<(base[g]+req[5]);
        if(req[3]==35){assert(cmd==17);++reads;*count=2;rx[1]=low[g];}
        else if(req[6]==high[g])highMask|=bit;
        else {assert(req[6]==low[g]);highMask&=~bit;}
    }
    uint32_t reply[9]={0,1,0,0,0,4+4*(*count),h,rx[0],*count>1?rx[1]:0};
    return loseAt==seq?-2:ml_reply(reply,h,rx,count);
}
} }
''')
        profiles.append([*motion,'-DHES_UI_MEMLAT','-DHES_BALDUR_MEMLAT_SOURCE="'+str(header)+'"','-I',here.parent/'display'])
    for extra in profiles+[[],['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP'],motion,
                  ['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP','-DHES_EDGE_INPUT','-DHES_WS_OVERLAP',
                   '-DHES_BLANK_PACE','-DHES_FRAME_BW','-DHES_FRAME_VOTE','-DHES_PANEL_WAKE','-DHES_IDLE_POWER','-DHES_C4'],
                  ['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP','-DHES_EDGE_INPUT','-DHES_WS_OVERLAP',
                   '-DHES_BLANK_PACE','-DHES_FRAME_BW','-DHES_FRAME_VOTE','-DHES_PANEL_WAKE','-DHES_IDLE_POWER'],
                  ['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP','-DHES_EDGE_INPUT','-DHES_WS_OVERLAP',
                   '-DHES_BLANK_PACE','-DHES_FRAME_BW','-DHES_FRAME_VOTE','-DHES_PANEL_WAKE'],
                  ['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP','-DHES_EDGE_INPUT','-DHES_WS_OVERLAP'],
                  ['-DHES_SYNC_PAIR','-DHES_BALDUR_DESKTOP','-DHES_EDGE_INPUT'],['-DHES_PANEL_WAKE','-DHES_FRAME_VOTE'],
                  ['-DHES_PANEL_WAKE','-DHES_FRAME_VOTE','-DHES_SYNC_PAIR'],
                  [*motion,'-DHES_PERF']]:
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17',*flags,*extra,'-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',here,
                        str(file),'-o',tmp+'/test'],check=True)
        subprocess.run([tmp+'/test'],check=True,timeout=10)
