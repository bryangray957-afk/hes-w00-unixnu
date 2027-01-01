"""Exercise the actual HES driver with a fake IOKit, MMIO and panel clock."""
import os
from pathlib import Path
import subprocess, tempfile
display=Path(__file__).resolve().parents[1]/'display'
src=(display/'HesDpu.cpp').read_text()
pre=r'''
#include <cstdio>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <map>
#include <string>
#include "HesDpuPolicy.h"
using namespace hesdpu;
using IOOptionBits=unsigned;
using IOByteCount=size_t;
constexpr int kernel_task=0,kIOMemoryPhysicallyContiguous=1,kIODirectionInOut=2,kIOReturnSuccess=0,kIOMemoryMapperNone=0;
struct IOMemoryMap{
    unsigned refs=0,creates=0;
    size_t length=HalfBytes;
    size_t getLength(){return length;}
    uintptr_t getVirtualAddress(){return 4096;}
    IOMemoryMap *map(){if(!refs)++creates;++refs;return this;}
    void release(){assert(refs);--refs;}
};
struct OSObject{
    int refs=1;
    void retain(){++refs;}
    void release(){assert(refs>0);--refs;}
};
static uint64_t pool=0x100000000ull;
struct IOMemoryDescriptor:OSObject{
    IOMemoryMap *map(int){static IOMemoryMap view;view.length=length;return view.map();}
    int pins=0;
    unsigned queries=0,run=0;
    uint64_t pa=(pool+=0x2000000);
    size_t length=Bytes;
    int prepare(){++pins;return 0;}
    void complete(){assert(pins>0);--pins;}
    size_t getLength(){return length;}
    uint64_t getPhysicalSegment(size_t off,size_t *len,int){
        assert(pins && off<length);*len=length-off;
        ++queries;
        if(!run)return pa+off;
        if(*len>run)*len=run;
        return pa+off+(off/run)*4096;
    }
};
struct IOBufferMemoryDescriptor:IOMemoryDescriptor{
    void *data;
    void *getBytesNoCopy(){return data;}
    static IOBufferMemoryDescriptor *inTaskWithOptions(int,int,size_t n,int){
        auto s=new IOBufferMemoryDescriptor;
        s->length=n;s->data=calloc(1,n);return s;
    }
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(int,int,size_t n,uint64_t){
        return inTaskWithOptions(0,0,n,0);
    }
};
static std::map<uintptr_t,unsigned> regs;
constexpr uintptr_t M=0x9800000,S=0x15000000,C=S+5*4096,F=M+Dsi[0]+0xac,T=M+Dsi[0]+0x214;
static unsigned mode=3,writes,freeze,formatWrites,flushes;
static bool busy,stall,skipSecond,stopAfterFirst;
static unsigned samples;
void IOSleep(unsigned){
    if(freeze){--freeze;return;}
    ++samples;
    if(!(skipSecond && samples==2) && !(stopAfterFirst && samples>1))++regs[F];
    regs[T]+=320000;
    if(!stall)regs[M+Flush]=0;
}
void IODelay(unsigned){}
void IOLog(const char*,...){}
#ifdef HES_PANEL_CADENCE
static unsigned cadenceRecords,configRecords;
static std::string costRecord;
static uint64_t nowNs=1000000000;
uint64_t mach_absolute_time(){return nowNs+=100000;}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *n){*n=t;}
extern "C" void hes_record(const char *line){
    if(!strncmp(line,"MARK DPU COST ",14)){
        assert(costRecord.empty() && strlen(line)<95);
        costRecord=line;
    }
    if(!strncmp(line,"MARK DPU CAD ",13)){
        unsigned a,b,c,d,e,f,g,h,i;
        assert(strlen(line)<95 && sscanf(line,"MARK DPU CAD %x %x %x %x %x %x %x %x %x",
                &a,&b,&c,&d,&e,&f,&g,&h,&i)==9);
        assert(a && b==regs[F] && c && i==regs[M+Dsi[0]+0xa4]);
        ++cadenceRecords;
    }
    if(!strncmp(line,"MARK DPU INTF ",14))++configRecords;
}
#else
extern "C" void hes_record(const char*){}
#endif
extern "C" { uintptr_t hes_panic_bgra; }
extern "C" bool native_adreno_both_rings_fences(unsigned*a,unsigned*b,unsigned*c,unsigned*d){
    *a=2;*b=busy?1:2;*c=*d=1;return true;
}
using wait_result_t=int;
using thread_t=void*;
constexpr int KERN_SUCCESS=0;
static bool heart;
#ifdef HES_PANEL
uint64_t mach_absolute_time(){static uint64_t t=0;return t+=1000000000;}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *n){*n=t;}
extern "C" {
unsigned hes_preempt_slow,hes_ws_activity[7];
unsigned hes_usb_state(){return ~0u;}
unsigned hes_rank_scan(void *){return 0;}
void hes_prime_stats(unsigned *v){v[0]=v[1]=0;}
void hes_panel_cpu(unsigned *p){memset(p,0,11*sizeof(unsigned));}
void hes_wait_stats(unsigned *p){p[0]=p[1]=0;}
unsigned hes_panel_gpu(){return 0;}
}
#endif
extern "C" { volatile unsigned hes_ws_submit_ok,hes_ws_submit_fail; unsigned hes_diag_contacts,hes_diag_touch[5]; }
int kernel_thread_start(void(*)(void*,int),void*,thread_t*){return 0;}
void thread_deallocate(thread_t){}
bool PE_parse_boot_argn(const char*key,unsigned*v,size_t){*v=!strcmp(key,"hes-heart")?heart:mode;return true;}
'''
mock=r'''
bool mapMmio(MapWin &w,uint64_t pa,uint64_t){w.va=pa;return true;}
unsigned rd(uintptr_t b,unsigned o){return regs[b+o];}
void wr(uintptr_t b,unsigned o,unsigned v){
    if(b==M && o==Flush){
        ++flushes;
        assert(v==0x20003);
        for(unsigned off:{0u,4u,0x4cu,0x5cu})
            assert(regs[M+Vig[0]+off]==regs[M+Vig[1]+off]);
    } else if(b!=C){
        assert(b==M+Vig[0] || b==M+Vig[1]);
        assert(o==0 || o==4 || o==0x4c || o==0x5c);
        if(o!=0x4c)++formatWrites;
    }
    ++writes;regs[b+o]=v;
}
void cleanRange(uintptr_t,size_t){}
'''
tests=r'''
#ifdef HES_EDGE_PRESENT
#include "HesFrameCost.h"
static void testFrameCost(){
    auto record=[](unsigned ms,unsigned path,unsigned width=1440,unsigned stride=11520){
        nowNs=uint64_t(ms)*1000000;
        HesFrameCost c{};
        c.reused=ms!=1000;
        for(unsigned i=0;i<7;++i)c.point(i);
        c.record(path,width,2304,stride);
    };
    for(unsigned i=0;i<=8;++i)record(1000+500*i,5);
    assert(costRecord=="MARK DPU COST 3e8 1388 5 5a0 900 2d00 9 64 64 64 64 64 64 64");
    costRecord.clear();
    for(unsigned i=0;i<=8;++i)record(1000+500*i,13);
    assert(costRecord=="MARK DPU COST 3e8 1388 d 5a0 900 2d00 9 64 64 64 64 64 64 64 v8");
    costRecord.clear();
    for(unsigned i=0;i<8;++i)record(5500+500*i,5);
    record(9500,1);
    record(10000,1,720);
    record(10500,1,720,5760);
    // A gap, a change of shape, or a backwards clock must start a new sample.
    for(unsigned i=0;i<8;++i)record(11100+500*i,1,720,5760);
    assert(costRecord.empty());
    for(unsigned i=0;i<8;++i)record(1000+500*i,1,720,5760);
    assert(costRecord.empty());
    record(5000,1,720,5760);
    assert(costRecord=="MARK DPU COST 3e8 1388 1 2d0 900 1680 9 64 64 64 64 64 64 64");
}
#endif
#ifdef HES_FAST_PRESENT
#ifdef HES_GUARDED_SCANOUT
#include "scanout-guard.inc"
#endif
#include "fast-present.inc"
#ifdef HES_GUARDED_SCANOUT
#include "scanout-display.inc"
#endif
#endif
int main(int argc,char **argv){
    assert(argc==2);
    std::string arg(argv[1]);
#ifdef HES_EDGE_PRESENT
    if(arg=="cost"){testFrameCost();return 0;}
#endif
    assert(ready(~0u,0) && !ready(1,~0u) && advances(~1u,1));
    assert(!validPage(Panel) && !validPage(1ull<<40) && !validPage(1));
    Pipe pipes[4]={};
    for(unsigned i=0;i<4;i++)pipes[i]={Panel,Stride,H<<16|360,360*i};
    assert(layout(pipes,Panel)==0x60007);
    pipes[3].xy++;assert(!layout(pipes,Panel));
    for(unsigned hz:{60,90,120,165,185,240}){
        Edge clock;
        unsigned sent=0,prev=0;
        for(unsigned tick=1;tick<=960;tick++){
            unsigned value=(tick*hz/960)*320000u;
            if(clock.poll(value,tick,16,true)){
                assert(value!=prev && !clock.disabled);
                prev=value;sent++;
            }
        }
        assert(sent>=40 && sent<=65);
    }
    Edge resumed;
    resumed.prime(~0u,100,100);
    assert(!resumed.primed && !resumed.disabled);
    resumed.prime(100,100,100);
    assert(resumed.primed && !resumed.poll(100,190,100,true));
    resumed.prime(101,195,100);
    assert(resumed.poll(101,200,100,true) && !resumed.poll(101,300,100,true));
    resumed.prime(200,2000,100);
    assert(!resumed.poll(200,2099,100,true) && resumed.poll(201,2100,100,true));
    assert(!resumed.poll(201,2200,100,true));
    assert(resumed.poll(201,2400,100,true) && resumed.disabled);
    resumed.prime(299,9000,100);
    assert(resumed.disabled && resumed.last==201);
    Edge e;
    assert(!e.poll(1,1,100) && !e.poll(2,40,100) && !e.poll(2,92,100));
    assert(e.poll(3,101,100) && !e.poll(6,5000,100) && e.poll(7,5100,100));
    for(bool stamp:{false,true}){
        Edge blocked;
        unsigned count=0xfff00000u;
        uint64_t now=0;
        assert(!blocked.poll(count,now,100,stamp));
        for(unsigned i=0;i<500;i++){
            const unsigned gap=2+i%4;
            count+=gap*(stamp?320000:1);
            now+=gap*100;
            assert(blocked.poll(count,now,100,stamp) && !blocked.disabled);
            assert(!blocked.poll(count,now+1,100,stamp));
        }
        assert(!blocked.poll(count-1,now+100,100,stamp));
        assert(!blocked.poll(count,now+200,100,stamp));
        assert(blocked.poll(count,now+300,100,stamp) && blocked.disabled);
    }
    for(unsigned i=0;i<2;i++){
        auto v=M+Vig[i];regs[v]=0x237ff;regs[v+4]=0x03020001;regs[v+8]=0x80000000;regs[v+0x4c]=Panel;regs[v+0x14]=H<<16|720;
        regs[v+0x18]=720*i;regs[v+0x5c]=Stride;
    }
    regs[S+0x20]=2;regs[S+0x24]=8;regs[S+0x800]=0x80020800;
    regs[S+0xc00]=3;regs[S+4096+12]=1<<16;regs[S+4096+0x80c]=1;
    heart=arg=="heart";
    if(arg=="probe")mode=1;
    if(arg=="legacy")mode=2;
    if(arg=="compressed")regs[M+Vig[1]+8]|=1;
    if(arg=="weird")regs[M+Vig[1]]=0xc00237ff;
    if(arg=="unpack")regs[M+Vig[1]+4]=0;
    if(arg=="stride")regs[M+Vig[1]+0x5c]++;
    if(arg=="unknown")regs[S+0x800]=0;
    if(arg=="shared"){regs[S+0x804]=0x80000801;regs[S+0xc04]=3;}
    if(arg=="overlap")regs[S+0x804]=0x80000800;
    if(arg=="secure")regs[S+0x800]=0x80030800;
    if(arg=="stage1")regs[C]=1;
    if(arg=="va32")regs[S+4096+0x80c]=0;
    if(arg=="noedge")freeze=2;
    skipSecond=arg=="onegap";
    stopAfterFirst=arg=="onethenstuck";
    if(arg=="fault")regs[C+0x58]=2;
    if(arg=="range")regs[S+0x24]=0xf0000008;
    if(arg=="flush"){regs[M+Flush]=1;stall=true;}
    hes_dpu_start(Panel,W,H+(arg=="height"),Stride);
    if(!gDpu.live){
        assert(!writes && !hes_dpu_target());
        assert(arg=="height" || arg=="probe" || arg=="stride" || arg=="unknown" || arg=="shared" ||
               arg=="overlap" || arg=="secure" || arg=="stage1" || arg=="va32" || arg=="noedge" ||
               arg=="fault" || arg=="range" || arg=="flush" || arg=="onethenstuck");
        return 0;
    }
    assert(gDpu.flushMask==0x20003 && te && counter);
#ifdef HES_PANEL_CADENCE
#ifdef HES_FAST_PRESENT
#ifdef HES_GUARDED_SCANOUT
    if(arg.find("guard-")==0){testBorrow(arg);return 0;}
#endif
    testQueued(arg);
    return 0;
#endif
    if(arg=="cadence"){
        regs[M+Dsi[0]+0xa4]=0x43210;
        assert(hes_dpu_commit(hes_dpu_target()));
        assert(hes_dpu_commit(hes_dpu_target()));
        assert(cadenceRecords==1 && configRecords==1);
        nowNs+=4000000000ULL;
        assert(hes_dpu_commit(hes_dpu_target()));
        assert(cadenceRecords==2 && configRecords==1);
        auto saved=cadenceRecords;
        stall=true;
        nowNs+=4000000000ULL;
        assert(!hes_dpu_commit(hes_dpu_target()) && cadenceRecords==saved);
        Cadence trace{};
        unsigned stamp=0xfffc0000u;
        uint64_t t=1;
        auto step=[&](unsigned us,unsigned delta,unsigned span=0){
            t+=us*1000;
            stamp+=delta;
            trace.observe(stamp,t,t+uint64_t(span)*1000);
        };
        step(1,0);
        for(unsigned i=0;i<7;i++){step(4000,0);step(4333,160000);}
        assert(trace.shortTE==6 && !trace.longTE && !trace.otherTE);
        step(16667,320000); // missed reads must not look like a 60 Hz interval
        step(16667,320000);
        assert(!trace.longTE);
        for(unsigned i=0;i<4;i++){step(4000,0);step(4000,0);step(4000,0);step(4667,320000);}
        assert(trace.longTE==3);
        step(1000,12345);
        assert(trace.otherTE==1);
        step(1000,320000,6000);
        step(7000,320000);
        trace.observe(~0u,t,t);
        step(1,320000);
        step(1,320000);
        assert(trace.longTE==3);
        assert(trace.latch(1000,16666666) && !trace.slow);
        assert(!trace.latch(4000000999ULL,16666667) && trace.slow==1);
        assert(trace.latch(4000001000ULL,1) && trace.waiting==33333334);
        return 0;
    }
#endif
    assert(ptTable(67)[Pages-1]==leafEntry(Panel+Bytes-4096));
    assert(hes_dpu_sync(10,100)==1);IOSleep(1);assert(hes_dpu_sync(110,100)==2);
    assert(hes_dpu_counts[SyncCalls]==2 && hes_dpu_counts[Edges]==1 && hes_dpu_counts[Software]==0);
    for(int n=1;n<=3;n++)hes_dpu_sync(110+n*100,100);
    assert(!te && !edge.disabled);
    for(int n=1;n<=4;n++)hes_dpu_sync(410+n*100,100);
    assert(edge.disabled);
    assert(hes_dpu_counts[SyncCalls]==9 && hes_dpu_counts[Software]>=2);
    assert(!hes_dpu_counts[Programs] && !hes_dpu_counts[Latches] && !hes_dpu_counts[Lost]);
    OSObject obj[3];IOMemoryDescriptor fp[3];
    for(auto &buf:fp)buf.length=HalfBytes;
    busy=true;assert(!hes_dpu_rgba16(obj,fp) && !hes_dpu_bgra(obj,fp));busy=false;
    if(arg=="reuse" || arg=="wrapper"){
        assert(hes_dpu_rgba16(obj,fp) && fp->queries==1);
        for(unsigned k=0;k<12;k++){
            assert(!hes_dpu_rgba16(obj+(arg=="wrapper"),fp));
            assert(hes_dpu_commit(hes_dpu_target()) && !wide);
            assert(front==addr(k%2) && formatWrites==12 && !allowHalf);
        }
        assert(owns(front) && fp->queries==1 && fp->pins==1);
        assert(!hes_dpu_rgba16(obj+1,fp+1) && !wide && !fp[1].pins);
        assert(!hes_dpu_rgba16(obj,fp) && !wide && owns(front));
        assert(hes_dpu_bgra(obj+1,fp+1) && !wide && owns(front));
        assert(!hes_dpu_rgba16(obj,fp) && formatWrites==12);
        return 0;
    }
    if(arg=="runs" || arg=="hole"){
        fp->run=13*4096;
        if(arg=="hole"){
            fp->pa=Panel-9*4096;
            assert(!hes_dpu_rgba16(obj,fp) && !fp->pins && !flushes);
            for(unsigned i=0;i<HalfPages;i++)assert(!ptTable(35)[i]);
            return 0;
        }
        assert(hes_dpu_rgba16(obj,fp) && fp->queries==(HalfPages+12)/13);
        for(unsigned i=0;i<HalfPages;i++)
            assert(ptTable(35)[i]==leafEntry(fp->pa+4096ull*(i+i/13)));
        return 0;
    }
    if(arg=="alternate" || arg=="sparse"){
        for(unsigned i=0;i<2;i++){
            assert(hes_dpu_rgba16(obj,fp) && wide);
            auto p=hes_dpu_target();
            assert(p && hes_dpu_commit(p) && !wide);
            if(!i && arg=="sparse")for(unsigned k=0;k<9;k++)assert(hes_dpu_commit(hes_dpu_target()));
        }
        assert(allowHalf==(arg=="sparse"));
        if(!allowHalf){
            unsigned changes=formatWrites;
            for(unsigned k=0;k<20;k++){
                assert(!hes_dpu_rgba16(obj,fp));
                assert(hes_dpu_commit(hes_dpu_target()) && !wide && formatWrites==changes);
            }
        }
        return 0;
    }
    if(arg=="cpuonly"){
        assert(!monitor && !hes_dpu_rgba16(obj,fp) && !hes_dpu_bgra(obj,fp));
        auto a=hes_dpu_target();assert(a && hes_dpu_commit(a));
        auto b=hes_dpu_target();assert(b && b!=a && hes_dpu_commit(b));
        assert(hes_dpu_target()==a && !wide && !fp->pins);
        assert(hes_dpu_counts[Programs]==2 && hes_dpu_counts[Latches]==2 && !hes_dpu_counts[BootReturns]);
        return 0;
    }
    if(arg=="heart"){
        assert(monitor && !hes_dpu_rgba16(obj,fp) && !hes_dpu_bgra(obj,fp));
        progressTick();
        auto a=hes_dpu_target();assert(a && hes_dpu_commit(a));
        auto b=hes_dpu_target();assert(b && b!=a);
#ifdef HES_PANEL
        hes_panel_usb_done();progressTick();
        unsigned pos=(H-430+8)*W+788;
        assert(a[pos]==0xffffffff && !b[pos] && hesPanel.count==1);
        assert(!hesPanel.reader && hesPanel.usbBefore==1);
        assert(!a[(H-430)*W-1] && !a[(H-99)*W]);
#else
        unsigned pos=(H-128)*W+336;
        assert(a[pos]==0xff42efc0u && !b[pos]);
        auto before=a[pos+96];
        for(unsigned i=0;i<5;++i){
            assert(a[pos+24*W+i*160+96]==0xffffffffu);
            hes_diag_touch[i]=1;
        }
        hes_diag_contacts=1;hes_ws_submit_ok=1;hes_ws_submit_fail=1;
        progressTick();
        for(unsigned i=0;i<5;++i)assert(a[pos+24*W+i*160+96]==0xff101020u);
        assert(beats==2 && latchedFrames==1 && before!=a[pos+96]);
        for(unsigned i:{1u,2u,3u,4u})assert(a[pos+i*160+96]==0xff101020u);
#endif
        assert(hes_dpu_commit(b) && latchedFrames==2);
        painting=uintptr_t(a);assert(!hes_dpu_target());painting=0;
        assert(hes_dpu_target()==a);
        hes_dpu_boot();assert(!hes_panic_bgra);progressTick();
        assert(beats==3 && !painting);
        return 0;
    }
    if(arg=="busycopy"){
        assert(hes_dpu_rgba16(obj,fp));
        busy=true;
        auto a=hes_dpu_target();assert(a && front==addr(2) && wide);
        assert(hes_dpu_commit(a) && front==addr(0) && !wide);
        assert(hes_panic_bgra==uintptr_t(a));
        auto b=hes_dpu_target();assert(b && a!=b && front==addr(0));
        assert(hes_dpu_commit(b) && front==addr(1));
        assert(hes_panic_bgra==uintptr_t(b));
        busy=false;
        assert(hes_dpu_rgba16(obj,fp) && wide);
        assert(!hes_panic_bgra);
        return 0;
    }
    if(arg=="legacy" || arg=="compressed" || arg=="weird" || arg=="unpack"){
        assert(!allowHalf && !hes_dpu_rgba16(obj,fp) && !flushes && !fp->pins);
        return 0;
    }
    assert(allowHalf);
    if(arg=="short" || arg=="lastpage"){
        if(arg=="short")fp->length=HalfBytes-1;
        else fp->pa=(1ull<<40)-HalfBytes+4096;
        assert(!hes_dpu_rgba16(obj,fp) && !flushes && !fp->pins);
        for(unsigned i=0;i<HalfPages;i++)assert(!ptTable(35)[i]);
        return 0;
    }
    if(arg=="halfstall" || arg=="halfrecover"){
        stall=arg=="halfstall";freeze=stall?0:50;
        assert(!hes_dpu_rgba16(obj,fp) && !gDpu.live && (regs[C]!=0)==stall);
        assert(fp->pins && flushes==2 && owns(Panel));return 0;
    }
    if(arg=="half" || arg=="mutate"){
        assert(hes_dpu_rgba16(obj,fp) && wide && formatWrites==6 && flushes==1);
        assert(owns(addr(2),true) && regs[M+Vig[0]]==0x23fff && regs[M+Vig[0]+4]==0x03010002);
        assert(regs[M+Vig[1]+0x5c]==11520 && ptTable(35)[HalfPages-1]==leafEntry(fp->pa+HalfBytes-4096));
        assert(!hes_dpu_rgba16(obj,fp) && !hes_dpu_bgra(obj,fp));
        if(arg=="mutate"){
            regs[M+Vig[1]+4]=0;
            assert(!hes_dpu_rgba16(obj+1,fp+1) && !gDpu.live && flushes==1 && fp->pins);return 0;
        }
        assert(hes_dpu_rgba16(obj+1,fp+1) && formatWrites==6 && flushes==2);
        assert(hes_dpu_rgba16(obj,fp) && formatWrites==6 && flushes==3);
        fp[2].length=Bytes;
        assert(hes_dpu_bgra(obj+2,fp+2) && !wide && owns(addr(3)) && formatWrites==12);
        assert(!ptTable(51)[Pages] && !ptTable(51)[HalfPages-1] && !fp[1].pins);
        assert(hes_dpu_rgba16(obj,fp) && wide);
        hes_dpu_boot();assert(owns(Panel) && !wide && formatWrites==24 && flushes==6);
        return 0;
    }
    auto a=hes_dpu_target();assert(a);
    if(arg=="tlb"){
        regs[C+0x7f4]=1;
        OSObject surface;IOMemoryDescriptor mem;
        assert(!hes_dpu_bgra(&surface,&mem) && !gDpu.live && mem.pins==1 && mem.refs==2);
        return 0;
    }
    if(arg=="lost"){
        regs[M+Vig[0]+0x4c]=123;auto before=writes;
        assert(!hes_dpu_commit(a) && !gDpu.live && before==writes);
        assert(hes_dpu_counts[Lost]==1 && !hes_dpu_counts[Programs] && !hes_dpu_counts[Latches]);
        return 0;
    }
    if(arg=="stall" || arg=="recover"){
        stall=arg=="stall";freeze=stall?0:50;
        assert(!hes_dpu_commit(a) && !gDpu.live && (regs[C]!=0)==stall);
        assert(hes_dpu_counts[Programs]==1 && !hes_dpu_counts[Latches] && hes_dpu_counts[Lost]==1);
        assert(hes_dpu_counts[BootReturns]==unsigned(!stall));
        assert(slots[0].memory->pins==1);return 0;
    }
    assert(arg=="flip" || arg=="onegap");
    assert(hes_dpu_commit(a) && front==addr(0) && !hes_dpu_commit(a));
    auto b=hes_dpu_target();assert(b && a!=b && hes_dpu_commit(b));
    assert(hes_dpu_target()==a && hes_dpu_commit(a));
    assert(hes_panic_bgra==uintptr_t(a));
    assert(hes_dpu_front()==0);
    OSObject surface[4];IOMemoryDescriptor mem[4];
    mem[3].pa=Panel;
    assert(!hes_dpu_bgra(surface+3,mem+3) && !mem[3].pins);
    for(int i=0;i<3;i++){
        assert(hes_dpu_bgra(surface+i,mem+i) && mem[i].pins==1);
        assert(hes_dpu_front()>=2 && hes_dpu_front()<4);
        assert(!hes_panic_bgra);
        assert(!hes_dpu_bgra(surface+i,mem+i));
        assert(ptTable(3+16*(2+i%2))[0]==leafEntry(mem[i].pa));
    }
    assert(mem[0].pins==0 && surface[0].refs==1 && mem[1].pins==1 && flips==6);
    hes_dpu_boot();assert(front==Panel && regs[M+Vig[1]+0x4c]==Panel);
    assert(hes_dpu_counts[Programs]==6 && hes_dpu_counts[Latches]==6);
    assert(hes_dpu_counts[BootReturns]==1 && !hes_dpu_counts[Lost]);
}
'''
code=pre+src[src.index('#include "HesDpuPolicy.h"'):src.index('bool mapMmio')]+mock+src[src.index('struct DpuState'):]+tests
cases='heart busycopy half mutate short lastpage halfstall halfrecover legacy compressed weird unpack flip height probe stride unknown shared overlap secure stage1 va32 noedge fault range flush tlb lost stall recover'.split()
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'sim'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-I',display,'-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    cases.extend(['onegap','onethenstuck','alternate','sparse','reuse','wrapper','runs','hole'])
    for case in cases:subprocess.run([exe,case],check=True)
    subprocess.run([os.environ.get('CXX','clang++'),'-DHES_PANEL','-std=c++17','-I',display,'-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe,'heart'],check=True)
    cases.append('panel')
    subprocess.run([os.environ.get('CXX','clang++'),'-DHES_CPU_SCANOUT','-std=c++17','-I',display,'-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe,'cpuonly'],check=True)
    cases.append('cpuonly')
    subprocess.run([os.environ.get('CXX','clang++'),'-DHES_PANEL_CADENCE','-std=c++17','-I',display,'-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    for scenario in ('cadence','lost','stall','recover','flip','noedge'):
        subprocess.run([exe,scenario],check=True)
        cases.append('cadence-'+scenario)
    subprocess.run([os.environ.get('CXX','clang++'),'-DHES_CPU_SCANOUT','-DHES_PANEL_CADENCE','-DHES_FAST_PRESENT',
                    '-std=c++17','-I',display,'-I',display.parent/'tests','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],
                   input=code,text=True,check=True)
    for scenario in ('queue','timerfail','cancel','stop','stuck','fsr','deadline','wrap','reflush',
                     'shortboot','generation','invalidate','replace','lostpipe'):
        subprocess.run([exe,scenario],check=True)
        cases.append('timer-'+scenario)
    subprocess.run([os.environ.get('CXX','clang++'),'-DHES_CPU_SCANOUT','-DHES_PANEL_CADENCE','-DHES_FAST_PRESENT',
                    '-DHES_EDGE_PRESENT','-std=c++17','-I',display,'-I',display.parent/'tests',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe,'cost'],check=True)
    cases.append('frame-cost')
    for scenario in ('ok','fast','tewrap','idle','slow','unverified','invalid','changed',
                     'noac','noa4','note','longte','skipped','delayed','flush','fault',
                     'owner','cancel','generation','boot','stall'):
        subprocess.run([exe,'pipe-'+scenario],check=True)
        cases.append('pipe-'+scenario)
    subprocess.run([os.environ.get('CXX','clang++'),'-DHES_CPU_SCANOUT','-DHES_PANEL_CADENCE','-DHES_FAST_PRESENT',
                    '-DHES_EDGE_PRESENT','-DHES_GUARDED_SCANOUT','-DHES_GPU_PRESENT','-DHES_QUEUED_SCANOUT','-std=c++17','-I',display,'-I',display.parent/'tests',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=code,text=True,check=True)
    for scenario in ('a2d','a2d-bgra','a2d-timeout','a2d-rotate','a2d-rotate-bgra',
                     'yield-rotate','yield-edge','yield-refuse','yield-stop','yield-limit',
                     'a2d-rotate-refuse','a2d-rotate-fault','a2d-rotate-missed','a2d-retry',
                     'a2d-mixed','a2d-mixed-bgra','a2d-mixed-fault','a2d-mixed-missed',
                     'direct-rotate','direct-rotate-missed','direct-rotate-timeout',
                     'proof','bgra','bgra-evict','flip','evict','stale','reset','pending','previous','late','timeout',
                     'rollback','stop','reuse','cpu','fault','timer','nocopy','overlap','stress',
                     'recheck','recheck-evict','triple','triple-evict','pace',
                     'view','view-cancel','view-stop','view-stale','view-refuse','view-reenter',
                     'source-repeat','source-fast','source-fault','source-gpu','source-reset','source-busy'):
        subprocess.run([exe,'guard-'+scenario],check=True)
        cases.append('guard-'+scenario)
print('HES DPU simulation ASan/UBSan OK',len(cases),'scenarios')
