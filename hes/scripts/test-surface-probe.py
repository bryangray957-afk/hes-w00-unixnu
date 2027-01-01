"""Run the HES presenter transformation and inject work at each source-read boundary."""
import json, os, re, runpy, subprocess, tempfile, zlib
from pathlib import Path
import watch190

def usb_replay(trace,report):
    # Replay the actual presenter's messages through the 96-byte kernel
    # record, four DD fragments and host parsers. Each USB read ends in
    # the middle of a record. A lost fragment must never prove completion.
    here=Path(__file__).parent
    summarize=runpy.run_path(str(here/'boot-events.py'))['summarize']
    timeline=runpy.run_path(str(here/'login-display-report.py'))['timeline']
    messages=[s[s.index('MARK '):] for s in trace.splitlines() if 'MARK ' in s]
    wide='MARK RT 2147483648 ffffffff 1/ffffffff 4 2000 200/200/200 3fff 16fff ffffffc0 3fff3fff/3fff3fff'
    assert len(wide)==95
    messages+=['MARK TEX 1 5139','MARK TEX 1 473c',wide]
    frames=[]
    for index,s in enumerate(messages,1):
        assert 0<len(s.encode('ascii'))<96
        record=s.encode().ljust(96,b'\0')
        for part in range(4):
            seq=len(frames)+1
            number=((0x30000000|index)<<2)|part
            body=(f'HES243-DD000243{seq:08X}{100+seq:08X}{number:08X}'+
                  record[24*part:24*part+24].hex().upper()+'-').encode()
            frames.append(watch190.decode_d9(body+b'%08X'%zlib.crc32(body)))
    def read(events,entry=1):
        return list(summarize(json.dumps(dict(entry=entry,ep0=events[i:i+5]))
                              for i in range(0,len(events),5)))
    output=read(frames)
    assert [s.split(' ',3)[3] for s in output]==messages
    assert '第 95–97 帧在已记录写入完成后' in '\n'.join(report(output))
    text='\n'.join(timeline(output))
    assert '直接导入 1440×2304 IOSurface BGRA' in text and 'iosurface_alloc_err' in text
    for kind in ('FLOW','TAP'):
        start=4*next(i for i,s in enumerate(messages) if s.startswith(f'MARK {kind} 96 '))
        for pos in range(start,start+4):
            interrupted=read(frames[:pos]+frames[pos+1:])
            assert any('INCOMPLETE' in s for s in interrupted)
            summary='\n'.join(report(interrupted))
            assert '第 96 帧的写入或采样记录缺失' in summary
            assert '在已记录写入完成后' not in summary and '围栏 d' not in summary
        split=read(frames[:start+4])+read(frames[start+4:],2)
        assert '在已记录写入完成后' not in '\n'.join(report(split))
    print('USB DD: 95-byte limit, split reads, missing frames and enumeration isolation passed')

local=Path(__file__).resolve().parents[1]/'display'
archive=(local/'archive.py').read_text()
exec(archive[archive.index('def cpu_only('):archive.index("# Keep the kernel recipe")])
os.environ.update(HES_DESKTOP='1',HES_METAL='1',HES_DPU='1',HES_HWSCHED_RENDER='1')
cpp=cpu_only((local.parents[1]/'upstream/drivers/GopFramebuffer/NativeLegacyDisplay.cpp').read_text())
probe=(local/'surface_probe.inc').read_text()
assert cpp.count(probe)==1
assert 'if(timedKickDeferred)return true;' in cpp
assert cpp.index(probe)<cpp.index('hes_wait_scanout(attempt.initial);')<cpp.index('flush_dcache64((addr64_t)source->')<cpp.index('descriptor->readBytes(offset,pixel,8)')
for obj in ('','d->'):
    assert ' '+obj+'snapshotPin.cancelPendingWork();'+obj+'hesPending={};' in cpp
assert cpp.count('bool hes_surface_state(')==1
assert cpp.count('if(!(hesAudit ? hesAuditHalfRows(')==1
blank=cpp[cpp.index('if(!native_legacy_fill_pixels('):cpp.index('request,blankLength)')]
assert blank.index('hes_boot_blank(')<blank.index('hes_dpu_boot()')
begin=cpp.index('            uint32_t *scaledScan=')
scaled=cpp[begin:cpp.index('            __asm__',begin)]
assert 'hes_dpu_boot()' not in cpp[cpp.rindex('noteScanTaken(request,&scanBlank);',0,begin):begin]
assert cpp.index('hes_scanout_sample(scaledOut,scaledBytes,')<cpp.index('finishTransfer(request,',begin)
converter=cpp[cpp.index('static bool convertHalfRows('):]
converter=converter[:converter.index('\n}',converter.index('static bool hesAuditHalfRows('))+2]
query=(local.parent/'gpu/surface_state.inc').read_text()
info=cpp[cpp.index('struct NativeAdrenoSurfaceFenceInfo {'):].split('};',1)[0]+'};'
kick=cpp[cpp.index('    bool kicking=false,rekick=false;'):cpp.index('    void kickOnce() {')]
submit_src=(local.parents[1]/'upstream/drivers/Adreno740/NativeAdrenoSubmit.cpp').read_text()
progress=submit_src[submit_src.index('bool NativeAdrenoSubmit::surfaceFenceProgress('):
                    submit_src.index('bool NativeAdrenoSubmit::hasAnyRetiring(')].replace('NativeAdrenoSubmit::','')
measure=cpp[cpp.index('        hessample::Points hesPoints'):cpp.index('        if(half && hesSample){',cpp.index('        hessample::Points hesPoints'))]
wait=(local/'scanout_sync.h').read_text().replace('#pragma once','')
for target in ('scaledScan','scan','bgraScan'):
    assert cpp.index('hesStable()',cpp.index('uint32_t *'+target+'='))<cpp.index('hes_dpu_commit('+target+')')
tick=cpp[cpp.index('    void vsyncTick() {'):cpp.index('    void startVsync() {')]
queue=r'''
struct TestQueue {
    bool primary=true,vsyncArmed=false,timedKickDeferred=false,gpuBypass=false,transferred=false;
    bool gopVsyncPll=false,client=false,valid=true;
    uint64_t vsyncInterval=160,vsyncNext=0,vsyncPllMaxSlew=0,vsyncPllAnchor=0,now=0,wake=0;
    unsigned vsyncHz=60,events=0,sync=2,head=1,last=512,done=0;
    TestQueue *vsyncTimer=this;
    bool vsyncWanted()const{return client || timedKickDeferred;}
    void armVsync(){if(vsyncTimer && vsyncWanted())vsyncArmed=true;}
    uint64_t mach_absolute_time(){return now;}
    uint64_t mach_continuous_time(){return now;}
    unsigned hes_dpu_sync(uint64_t,uint64_t){return sync;}
    void native_legacy_vsync_notify(TestQueue*,uint64_t,uint64_t,uint64_t){
        ++events; if(timedKickDeferred)kickSwapQueue();
    }
    void native_legacy_vsync_observed(unsigned,unsigned){}
    void wakeAtTime(uint64_t t){wake=t;}
    const unsigned *pendingSwapRequest()const{return head<=last?&head:nullptr;}
    bool isValidated(const unsigned *h){return h && valid;}
    void kickOnce(){
        if(!isValidated(pendingSwapRequest()))return;
        assert(head==done+1); ++head;++done;
        kickSwapQueue(); // the family's synchronous retirement
    }
''' + kick.replace(' override','') + tick + r'''
};
void exerciseQueue(){
    TestQueue q;
    q.kickSwapQueue();
    for(unsigned n=1;n<q.last;n++){
        assert(q.done==n && q.timedKickDeferred && q.vsyncArmed && !q.kicking);
        q.kickSwapQueue(); // another producer must not bypass an outstanding yield
        q.sync=1;q.now+=160;q.vsyncTick();
        assert(q.done==n && q.events==n-1 && q.wake==q.now+10);
        q.sync=2;q.now+=10;q.vsyncTick();
        assert(q.events==n && q.wake==q.now+140);
    }
    assert(q.done==q.last && !q.timedKickDeferred);
    q.vsyncTick();assert(!q.vsyncArmed);
    TestQueue cancelled;
    cancelled.kickSwapQueue();cancelled.valid=false;cancelled.vsyncTick();
    assert(cancelled.done==1 && !cancelled.timedKickDeferred);
    TestQueue sw;
    sw.sync=0;sw.kickSwapQueue();sw.vsyncTick();
    assert(sw.done==2 && sw.events==1 && sw.timedKickDeferred);
    TestQueue noTimer;
    noTimer.vsyncTimer=nullptr;noTimer.kickSwapQueue();
    assert(noTimer.done==noTimer.last && !noTimer.timedKickDeferred);
}
'''
code=r'''
#include "NativeLegacyRequest.h"
#include <cstdint>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
using IOByteCount=uint64_t;
#include "HesSurfaceSync.h"
#include "HesSourceSample.h"
HesSurfaceHistory hesSurfaceHistory{};
extern "C" { unsigned hes_present_counts[7]; }
unsigned active,calls,reads,commits,arms,sleeps,polls,hesCopies;
bool locked,busy,unknown,badPage,unwired;
uint32_t issued[2],done[2],genNr=3,epoch;
unsigned onPrepare,onSleep,onCopy,onSync,slotId;
struct NativeAdrenoWriteTarget {uint64_t first_pa,mid_pa,last_pa,byte_len;};
constexpr NativeAdrenoWriteTarget primary{4096,20480,36864,20480},other{8192,24576,40960,20480};
struct Job {
 bool active,writes_complete;
 uint32_t fence;
 unsigned ring,write_count;
 NativeAdrenoWriteTarget writes[1];
} jobs_[2];
void writeJob(unsigned r,unsigned f,bool complete=true,bool same=true){
    assert(!locked && !active);
    issued[r]=f;
    jobs_[r]={true,complete,f,r,1,{same?primary:other}};
    HesDraw draw{4,64,2,0,0,0xfff,0x62,11520,0,0x08ff059f,0x08ff059f,0x08ff059f,0x780,0x780,1,4};
    hesSurfaceHistory.record(jobs_[r].writes,1,complete,r,f,epoch,draw);
    if(same)++genNr;
}
void finish(unsigned r){done[r]=issued[r];jobs_[r].active=false;}
void inject(unsigned &op){
    unsigned action=op;op=0;
    if(action==1)writeJob(0,9);
    if(action==2)writeJob(1,13);
    if(action==3)busy=true;
    if(action==4){finish(0);writeJob(1,13);}
    if(action==5){writeJob(0,issued[0]+1);finish(0);}
    if(action==6){writeJob(0,issued[0]+1,true,false);finish(0);}
    if(action==7)++epoch;
    if(action==8){writeJob(0,issued[0]+1,false);finish(0);}
    if(action==9){writeJob(0,9,false);writeJob(1,13);}
    if(action==10)finish(0);
    if(action==11)writeJob(1,issued[1]+1);
}
bool offline;
bool hes_offline_frames(){return offline;}
constexpr int kIOReturnSuccess=0,kIOMemoryMapperNone=0;
struct Memory {
 unsigned getLength(){return 5*4096;}
 int prepare(){inject(onPrepare);if(unwired)return 1; ++active;return 0;}
 void complete(){assert(active==1);--active;}
 uint64_t getPhysicalSegment(uint64_t off,IOByteCount *n,int){
    *n=(badPage && off==8192)?1:4096;return 4096+2*off;
 }
};
uint64_t ticks;
uint64_t mach_absolute_time(){return ticks+=17000;}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t;}
std::string last,gen,src,box,rows;
void hes_record(const char *s){
 last=s;
 assert(last.size()<96);
 if(last.find("MARK FLOW ")==0 || last.find("MARK TAP ")==0 || last.find("MARK TRIO ")==0 ||
    last.find("MARK HOLD ")==0 || last.find("MARK RT ")==0 || last.find("MARK MIX ")==0)
    printf("1 tick=1 #critical-1 %s\n",s);
 if(!last.find("MARK ROWS "))rows=last;
 if(!last.find("MARK BOX "))box=last;
 if(!last.find("MARK GEN "))gen=last;
 if(!last.find("MARK SRC "))src=last;
}
'''+info+r'''
void hes_adreno840_irq_diag(uint32_t *v){for(unsigned i=0;i<6;++i)v[i]=~0u;}
bool IOLockTryLock(int){++calls;assert(!locked && !active);locked=!busy;return locked;}
void IOLockUnlock(int){assert(locked);locked=false;}
struct Submit {
 unsigned &recovery_epoch_=epoch;
 bool preemption(){return false;}
 void publishDisplayProgress(uint32_t *,uint32_t){}
 bool fenceProgress(uint32_t *sub,uint32_t *ret,uint32_t *rings){
    assert(locked); *sub=std::max(issued[0],issued[1]);*ret=std::max(done[0],done[1]);
    rings[0]=done[0];rings[1]=done[1];return !unknown;
 }
'''+progress+r'''
 bool softwareFenceStatus(uint32_t *sub,uint32_t *sw,uint32_t *rings){
  assert(locked && rings);*sub=9;*sw=7;return true;
 }
 uint64_t querySurfaceGen(uint64_t a,uint64_t b,uint64_t c,uint64_t bytes){
  assert(locked && bytes==20480);
  if(!a){assert(!b && !c);return 0;}
  assert(a==4096 && b==20480 && c==36864);
  return (uint64_t(2)<<32)|genNr;
 }
} submit;
struct State {bool published;Submit *submit;int lock;} g={true,&submit,0};
'''+query+r'''
bool timedKickDeferred;
int surfaceHandle;
const void *request=&surfaceHandle;
struct FakeMap{
 std::vector<unsigned> pixels=std::vector<unsigned>(1440*2304);
 unsigned *getVirtualAddress(){return pixels.data();}
 unsigned getLength(){return pixels.size()*4;}
} mapped,*source;
const uint8_t *halfTable();
unsigned hes_dpu_front(){return slotId;}
void armVsync(){assert(timedKickDeferred && !source && !locked && !active);++arms;}
#define OSSafeReleaseNULL(x) do{assert(x); x=nullptr;}while(0)
HesPendingFrame hesPending{};
void IOSleep(unsigned ms){
 assert(ms==1 && !active && !locked);
 ++sleeps;ticks+=1000000;
 inject(onSleep);
}
extern "C" bool native_adreno_both_rings_fences(uint32_t *a,uint32_t *x,uint32_t *b,uint32_t *y){
 assert(!locked && !active);
 ++polls;*a=issued[0];*b=issued[1];*x=done[0];*y=done[1];
 return g.published && (*a || *b);
}
'''+wait+r'''
void sample(Memory *memory){
 source=&mapped;timedKickDeferred=false;
'''+probe+r'''
 if(offline && copyId==9){
   assert(!hesSample && hesAudit);
   assert(std::string(hesFenceRow)=="no-match GEN 3 SUB 8 HW 8 SW 7 IRQ FFFFFFFF");
 }
 assert(!active && !locked && !busy && !unknown);
 if(onSync){
    inject(onSync);
    if(!hesStable(true))return;
    busy=false;
 }
 ++reads;
 const bool fullLinear=copyId>=95 && copyId<=97;
 const bool half=false;
 const unsigned format=0x42475241,sourceStride=5760,length=source->getLength();
'''+measure+r'''
 if(fullLinear){
    std::fill(mapped.pixels.begin(),mapped.pixels.end(),0);
    unsigned lit=copyId==96?6:1216;
    for(unsigned y=24;y<2304;y+=48)for(unsigned x=24;x<1440;x+=48)
      if(lit && (y<1028 || y>=1280 || x<596 || x>=848)){mapped.pixels[y*1440+x]=0xff123456;--lit;}
    assert(!lit);
 }
 const auto *dst=mapped.pixels.data();
 hesMeasure(dst);
 inject(onCopy);
 if(!hesStable())return;
 slotId=copyId&1;
 hesBands(dst);
 ++commits;
}
uint8_t lut[32768];
const uint8_t *halfTable(){return lut;}
struct View {
 void *ptr;
 uint64_t length;
 void *getVirtualAddress(){return ptr;}
 uint64_t getLength(){return length;}
};
constexpr unsigned width=1440,height=2304,pixels=width*height,length=pixels*4;
constexpr uint32_t clearColor=0xff000000u,drawColor=0xff123456u,guard=0xabcdef12u;
std::vector<uint32_t> boot(pixels+1),slot(pixels+1);
int path,commit,booted,bad;
void verify(const std::vector<uint32_t>& output){
 for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++){
   const bool content=x>=16 && x<width-16 && y>=6 && y<height-6;
   assert(output[y*width+x]==(content?drawColor:clearColor));
 }
 assert(output[pixels]==guard);
}
bool unchanged(const std::vector<uint32_t>& v){
 return std::all_of(v.begin(),v.end(),[](uint32_t p){return p==guard;});
}
uint32_t *hes_dpu_target(){return path==2?nullptr:slot.data();}
bool hes_dpu_commit(uint32_t *scan){
 assert(scan==slot.data() && !booted && unchanged(boot));
 verify(slot);++commit;return path!=1;
}
void hes_dpu_boot(){verify(boot);++booted;}
void native_legacy_transfer_observed(int,int,int){++bad;}
void exerciseScale(bool half){
 const bool primary=true;
 const uint32_t srcRect[]={0,0,1,1},dstRect[]={16,6,width-32,height-12};
 const unsigned sourceStride=half?8:4;
 uint64_t pixel=half?0x3c00000300020001ull:drawColor;
 lut[1]=0x12;lut[2]=0x34;lut[3]=0x56;
 View in{&pixel,path==3?1u:sourceStride},out{boot.data(),length};
 View *bootMapping=&out,*source=&in;
 struct {unsigned v_rowBytes;} video={4*width};
 constexpr int kIOReturnBadArgument=1,request=0;
 auto hesStable=[](){return true;};
'''+scaled+r'''
 assert(scaledOut==(path==0?slot.data():boot.data()) && scaledBytes==length);
}
'''+converter+queue+r'''
int main(){
 exerciseQueue();
 {
    HesSurfaceHistory h{};
    NativeAdrenoWriteTarget dst{4096,8192,12288,1440ull*2304*4};
    const auto read=[&](){return h.read(dst.first_pa,dst.mid_pa,dst.last_pa,dst.byte_len,0);};
    h.arm(93);
    assert(!h.trace(&dst,1));
    auto id=read().id;
    auto otherTarget=dst;otherTarget.mid_pa+=4096;
    assert(!h.trace(&otherTarget,1));
    for(unsigned i=0;i<4;++i){assert(h.trace(&dst,1));h.arm(93);}
    assert(!h.trace(&dst,1));
    h.arm(94);assert(h.trace(&dst,1));
    HesDraw draw{};draw.status=4;
    h.record(&dst,1,true,1,3,0,draw);
    assert(read().id==id && read().ring==1 && read().draw.status==4);
    h.record(&dst,1,true,0,9,0);
    assert(read().ring==0 && !read().draw.status && read().issued[1]==3);
    h.arm(0);assert(!h.trace(&dst,1));
    h.arm(95);h.reset(1);assert(!h.trace(&dst,1));
    assert(read().id!=id && !read().issued[0]);
 }
 for(path=0;path<4;path++)for(bool half:{false,true}){
   commit=booted=bad=0;
   std::fill(boot.begin(),boot.end(),guard);
   std::fill(slot.begin(),slot.end(),guard);
   exerciseScale(half);
   assert(commit==(path<2) && booted==(path==1 || path==2) && bad==(path==3));
   assert(unchanged(boot)==(path==0 || path==3) && unchanged(slot)==(path>=2));
 }
 std::fill_n(lut,32768,0);
 Memory m;
 issued[0]=done[0]=8;
 auto accept=[&](){
    const unsigned before=commits,n=hesCopies;
    sample(&m);
    assert(commits==before+1 && hesCopies==n+1 && !timedKickDeferred && source);
    assert(!active && !locked && !hesPending.head && !hes_present_counts[5]);
 };
 auto hold=[&](unsigned reason,bool copied=false){
    const unsigned before=commits,n=hesCopies,b=reads,a=arms;
    sample(&m);
    assert(hes_present_counts[5]==hesPending.attempts && hes_present_counts[1]);
    assert(!source && timedKickDeferred && hesPending.head==request && (hesPending.flags&reason)==reason);
    assert(!active && !locked && arms==a+1 && reads==b+unsigned(copied) && commits==before && hesCopies==n);
 };
 unwired=true;accept();assert(src.find("unwired")!=std::string::npos);unwired=false;
 badPage=true;accept();assert(src.find("no-key")!=std::string::npos);badPage=false;
 g.published=false;accept();assert(src.find("unknown")!=std::string::npos);g.published=true;
 accept();assert(gen.find("epoch=2 gen=3 sub=8 hw=8 sw=7 reset=0")!=std::string::npos);
 for(unsigned i=5;i<=94;i++){offline=i==9;accept();}
 assert(!sleeps && calls==186 && polls==94);
 // Actual helper reports READY before prepare injects a new surface writer.
 onPrepare=1;hold(HesPendingFrame::Late);
 assert(sleeps==24 && hesPending.required==9 && hesPending.initial[1]==8);
 const unsigned first=polls;
 hold(HesPendingFrame::Late);
 assert(polls==first+1 && sleeps==24);
 finish(0);accept();
 onPrepare=2;hold(HesPendingFrame::Late);
 assert(hesPending.required==(13ull<<32) && sleeps==48);
 finish(1);accept();
 onPrepare=5;accept();
 assert(hesCopies==97);
 // Completion during the global wait cannot authorize a subsequent writer.
 writeJob(0,11);onSleep=10;onPrepare=11;
 hold(HesPendingFrame::Late);
 assert(hesPending.initial[0]==2);
 finish(1);accept();
 // Writer 2 appears while waiting for writer 1. Never spend two budgets.
 issued[0]=done[0]=8;issued[1]=done[1]=12;
 hesSurfaceHistory.reset(epoch);
 onPrepare=1;onSleep=4;
 unsigned k=sleeps;hold(HesPendingFrame::Recheck);
 assert(sleeps==k+1 && hesPending.required==(13ull<<32));
 finish(1);accept();
 // Fallback jobs carry newer targets too, including both rings.
 issued[0]=done[0]=8;issued[1]=done[1]=12;
 hesSurfaceHistory.reset(epoch);
 onPrepare=9;hold(HesPendingFrame::Writer|HesPendingFrame::Fallback);
 assert(hesPending.required==(9ull|(13ull<<32)));
 finish(0);hold(HesPendingFrame::Writer);finish(1);accept();
 // Busy locks and missing progress don't mean CPU-only.
 onPrepare=3;hold(HesPendingFrame::Busy);busy=false;unknown=true;
 hold(HesPendingFrame::Unknown);unknown=false;accept();
 // A new submission, failed snapshot or reset during conversion cannot flip.
 for(unsigned op:{3u,5u,7u,8u}){
    onCopy=op;hold(HesPendingFrame::DuringCopy,true);
    busy=false;accept();
 }
 onCopy=6;accept(); // unrelated completed write
 // Detect completed changes, resets, incomplete manifests and new writers
 // before conversion. Busy or unrelated intermediate snapshots are hints
 // only. The end-of-copy test is still mandatory.
 for(unsigned op:{5u,7u,8u,11u}){
    onSync=op;hold(HesPendingFrame::DuringSync);
    if(op==11){assert(hesPending.required==(uint64_t(issued[1])<<32));finish(1);}
    accept();
 }
 onSync=6;accept();
 onSync=3;accept();
 onSync=3;onCopy=5;hold(HesPendingFrame::DuringCopy,true);accept();
 onSync=6;onCopy=3;hold(HesPendingFrame::DuringCopy,true);busy=false;accept();
 writeJob(0,issued[0]+1,true,false);k=sleeps;accept();assert(sleeps==k+8);finish(0);
 // An unavailable page key forces a global wait. Preserve the pair on retry.
 badPage=true;writeJob(0,issued[0]+1);hold(HesPendingFrame::Writer);
 k=sleeps;hold(HesPendingFrame::Writer);assert(sleeps==k);
 finish(0);badPage=false;accept();
 // Cancellation or a different head does not inherit the abandoned wait.
 busy=true;hold(HesPendingFrame::Busy);busy=false;request=&m;k=polls;
 accept();assert(polls==k+1);
 // Stress the same head across long contention on both sides of the copy.
 // No premature flip, no accumulating pin, resume as soon as contention clears.
 {
    const auto attempts=hes_present_counts[0],deferred=hes_present_counts[1];
    const auto locks=hes_present_counts[2],changed=hes_present_counts[4];
    busy=true;
    for(unsigned i=1;i<=512;i++){
        hold(HesPendingFrame::Busy);
        assert(hes_present_counts[5]==i && hes_present_counts[6]==(HesPendingFrame::Busy|HesPendingFrame::Recheck));
    }
    busy=false;
    for(unsigned i=1;i<=128;i++){
        onCopy=3;hold(HesPendingFrame::DuringCopy,true);busy=false;
        assert(hes_present_counts[5]==512+i && hes_present_counts[6]==(HesPendingFrame::Busy|HesPendingFrame::DuringCopy));
    }
    accept();
    assert(hes_present_counts[0]==attempts+641 && hes_present_counts[1]==deferred+640);
    assert(hes_present_counts[2]==locks+640 && hes_present_counts[4]==changed+128);
 }
 while(hesCopies<300)accept();
 assert(!active && !locked && last.find("MARK IRQ 256")==0 && last.size()==92);
 // Anonymous identities are per binding, not raw pages or DPU slots.
 {
 HesSurfaceHistory h{};
 auto stamp=[&](){return h.read(1,2,3,4,0);};
 unsigned id=stamp().id;
 assert(id && id==stamp().id && !stamp().issued[0]);
 NativeAdrenoWriteTarget w0{1,2,3,4};
 h.record(&w0,1,true,0,71,0);h.record(&w0,1,true,1,74,0);
 assert(stamp().issued[0]==71 && stamp().issued[1]==74 && !stamp().uncertain);
 h.record(&w0,1,false,0,75,0);assert(stamp().uncertain==1);
 assert(h.read(1,2,3,5,0).id!=id && h.read(1,2,4,4,0).id!=id);
 for(unsigned i=0;i<400;i++){
   NativeAdrenoWriteTarget texture{100+i,2,3,4};
   h.record(&texture,1,true,0,80+i,0);
 }
 assert(stamp().id==id && stamp().issued[1]==74);
 for(unsigned i=0;i<80;i++)h.read(10+i,2,3,4,0);
 assert(stamp().id!=id && !stamp().issued[0] && !stamp().issued[1]);
 h.record(&w0,1,true,0,88,0);
 assert(!h.read(1,2,3,4,1).issued[0]);
 HesSurfaceRead<NativeAdrenoSurfaceFenceInfo> wrap{};
 wrap.known=true;wrap.stamp.id=1;wrap.info.flags=3;wrap.info.ring_done[0]=0xfffffffe;
 wrap.info.surf_target[0]=1;assert(wrap.pending(0xffffffff)==1);
 wrap.info.ring_done[0]=2;assert(!wrap.pending(0xffffffff));
 // A busy last read can be retried once. A writer that arrived
 // during the yield still invalidates the converted private slot.
 HesPendingFrame pending{};
 unsigned yields=0,reads=0;
 auto pause=[&](){++yields;};
 auto snapshot=[&](){++reads;return wrap;};
 auto busy=wrap;busy.known=false;busy.info.detail_state=1;
 auto retry=busy;
 assert(!wrap.unchanged(retry));
 retry.retryFinal(pending,pause,snapshot);
 assert(wrap.unchanged(retry) && yields==1 && reads==1);
 retry=busy;retry.retryFinal(pending,pause,snapshot);
 assert(!wrap.unchanged(retry) && yields==1 && reads==1);
 pending={};retry=busy;
 retry.retryFinal(pending,pause,[&](){auto changed=wrap;changed.stamp.issued[0]=2;return changed;});
 assert(!wrap.unchanged(retry) && yields==2);
 pending={};retry=busy;
 retry.retryFinal(pending,pause,[&](){auto changed=wrap;++changed.info.recovery_epoch;return changed;});
 assert(!wrap.unchanged(retry) && yields==3);
 pending={};retry=busy;retry.info.detail_state=2;
 retry.retryFinal(pending,pause,snapshot);
 assert(!wrap.unchanged(retry) && !pending.flags && yields==3);
 }
 ticks=0;
 const unsigned w=1440,h=2304,pitch=w+16;
 std::vector<uint64_t> buf(pitch*h,~0ULL);
 std::vector<uint32_t> x(pitch*h,0xabadcafe),y=x;
 for(unsigned row=0;row<h;row++)std::fill_n(&buf[row*pitch],w,0);
 unsigned raw,alpha,lit,bounds[4]={};
 auto test=[&](unsigned id){
   assert(convertHalfRows(x.data(),x.size()*4,pitch*4,buf.data(),buf.size()*8,pitch*8,w,h));
   assert(hesAuditHalfRows(y.data(),y.size()*4,pitch*4,buf.data(),buf.size()*8,pitch*8,w,h,id,raw,alpha,lit,bounds));
   assert(x==y && y[w]==0xabadcafe);
 };
 test(1);assert(last=="MARK PIX 1 raw=0 alpha=0 lit=0 peak=0 pitch=11648");
 assert(!raw && !alpha && !lit && box.empty());
 lut[0x3c00]=255;
 buf[0]=0x3c00000000000000ULL;
 buf[1]=0x8000800080008000ULL;
 buf[2]=0x0000000000000001ULL;
 buf[(h-1)*pitch+w-1]=0x3c00000000003c00ULL;
 test(2);assert(last=="MARK PIX 2 raw=2 alpha=2 lit=1 peak=255 pitch=11648");
 assert(y[(h-1)*pitch+w-1]==0xffff0000u);
 assert(bounds[0]==1439 && bounds[1]==2303 && bounds[2]==1439 && bounds[3]==2303);
 assert(box=="MARK BOX 2 xy=1439,2303-1439,2303 rgb=ff0000 other=0");
 buf[10*pitch+55]=0x3c000000ULL;
 buf[17*pitch+3]=0x3c000000ULL;
 test(3);assert(box=="MARK BOX 3 xy=3,10-1439,2303 rgb=00ff00 other=1");
 buf[10*pitch+55]=buf[17*pitch+3]=0;
 box.clear();last.clear();test(0);assert(bounds[0]==1439 && bounds[1]==2303);assert(box.empty());assert(last.empty() && raw==2 && alpha==2 && lit==1);
 assert(!ticks && rows.empty());
 assert(convertHalfRows(x.data(),x.size()*4,pitch*4,buf.data(),buf.size()*8,pitch*8,w,h,33));
 assert(rows=="MARK ROWS 33 audit=0 us=17/17");
 assert(hesAuditHalfRows(y.data(),y.size()*4,pitch*4,buf.data(),buf.size()*8,pitch*8,w,h,32,raw,alpha,lit,bounds,32));
 assert(rows=="MARK ROWS 32 audit=1 us=17/17" && x==y && ticks==102000);
 assert(!hesAuditHalfRows(y.data(),y.size()*4,pitch*4,buf.data(),8,pitch*8,w,h,3,raw,alpha,lit,bounds));
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-O1','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',local,'-I',local.parents[1]/'upstream/drivers/GopFramebuffer',
                    '-x','c++','-','-o',exe],input=code,text=True,check=True)
    trace=subprocess.check_output([exe],text=True)
    assert 'MARK TRIO 97 s=101 grid=1216/6/1216 mid=0/0/0 diff=0/0/0' in trace
    assert 'MARK FLOW 95 1 4 9/0 9/0 0 ' in trace and 'MARK FLOW 96 1 5 9/d 9/d 0 ' in trace
    assert 'MARK RT 96 1 1/d 4 40 2/0/0 fff 62 2d00 0/8ff059f' in trace
    assert 'MARK MIX 96 1 1/d 780/780 1 4 8ff059f/8ff059f' in trace
    report=runpy.run_path(str(Path(__file__).with_name('frame-report.py')))['report']
    decoded='\n'.join(report(trace.splitlines()))
    assert '第 95–97 帧在已记录写入完成后仍出现明暗交替' in decoded
    assert '暂缓第 95 帧' in decoded and '源摘要 87ad5865，非黑 6/1440' in decoded
    assert '第 96 帧 Surface 1 写入队列 1，围栏 d' in decoded
    assert '行距 11520，窗口 0,0 至 1439,2303' in decoded and '混合 RB/SP 780/780' in decoded
    usb_replay(trace,report)
    if os.getenv('HES_TEST_TRACE'):print(trace,end='')
print('Surface submission races, 95–97 source samples, dual-ring retries, 512 swaps and scaled output passed')
