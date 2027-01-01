"""Exercise the exact HES firmware counters and the USB decoder together."""
from pathlib import Path
import ast
import json
import os
import re
import runpy
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
header = (here.parent/'display/HesFrameFlow.h').read_text()
parser = runpy.run_path(str(here/'panel-cadence.py'))
phases,paired=parser['phases'],parser['paired']

def check_gpu_times():
    source=r'''
#include <cstdint>
#include <cassert>
#include <cstdio>
static uint64_t clockMs;
#include <initializer_list>
#define HES_GPU_PANEL_COST 1
#define HES_CLICK_DETAIL 1
static unsigned activeHz=120;
extern "C" unsigned hes_hd224_rate(){return activeHz;}
static uint64_t mach_absolute_time(){return 24000*clockMs;}
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t*125/3;}
#include "HesGpuTimes.h"
#include "HesUpdateTime.h"
#include "HesCaCost.h"
#include "HesCaWake.h"
#include "HesWsDispatch.h"
#include <cstring>
static unsigned pid=1;
static bool renderServer=true;
static char mark[96]{};
static int kIOReturnUnsupported=-1;
static void proc_selfname(char *,unsigned){}
static bool isRenderServer(char *,unsigned){return renderServer;}
static unsigned proc_selfpid(){return pid;}
static char ubwcMark[96];
static void hes_record(const char *line){
    if(!strncmp(line,"MARK DPU UBWC ",14)){
        assert(!ubwcMark[0] && strlen(line)<sizeof ubwcMark);
        strcpy(ubwcMark,line);
        return;
    }
    assert(!mark[0] && strlen(line)<sizeof mark);
    strcpy(mark,line);
}
static int packet(unsigned value){
#include "update_observer.inc"
    return 1;
}
static int costPacket(unsigned value){
#include "update_costs.inc"
    return 1;
}
static constexpr int kIOReturnSuccess=0,kIOReturnBadArgument=-2,NativeAdrenoNoteWords=30;
static struct Note {unsigned kind=0x48455331,count=20,words[30]{};} note;
static int packedNote(bool kernel_=false){
    char name_[20]{};
#include "desktop_note.inc"
    return 1;
}
static int poolPacket(unsigned value){
#define HES_CA_POOL 1
#define HES_CA_READY 1
#define HES_CA_TRAFFIC 1
#include "update_costs.inc"
#undef HES_CA_TRAFFIC
#undef HES_CA_READY
#undef HES_CA_POOL
    return 1;
}
static int readyPacket(unsigned value){
#define HES_CA_TRAFFIC 1
#define HES_CA_READY 1
#include "update_costs.inc"
#undef HES_CA_READY
#undef HES_CA_TRAFFIC
    return 1;
}
static int wcPacket(unsigned value){
#define HES_CA_TRAFFIC 1
#include "update_costs.inc"
#undef HES_CA_TRAFFIC
    return 1;
}
int main(){
    for(unsigned i=0;i<256;i++){
        const auto bits=HesWsDispatch::flags(i&1,i&2,i&4,i&8,i&16,i&32,i&64,i&128);
        assert(bits==i && HesWsDispatch::async(bits,false)==!i);
        assert(HesWsDispatch::async(bits,true)==(!i || i==64));
    }
    HesCaCost costs{};
    costs.start(1000000);
    costs.enter(HesCaCost::Resource,1100000);
    costs.enter(HesCaCost::Reset,1600000);
    costs.enter(HesCaCost::Resource,2600000);
    costs.enter(HesCaCost::Other,3100000);
    assert(costs.ns[HesCaCost::Resource]==1000000);
    assert(costs.ns[HesCaCost::Reset]==1000000);
    costs.saved(25u<<20);
    costs.calls=32|64;
    HesCaReport reporter{};
    reporter.finish(1000000,4000000,4100000,4200000,3300000,costs);
    assert(!reporter.take().end);
    reporter.finish(25000000,28000000,28500000,29000000,3300000,costs);
    reporter.finish(31000000,65000000,65500000,66000000,27000000,costs);
    auto c=reporter.take();
    assert(c.end==66000000 && !reporter.take().end && c.words[6]==104);
    assert(HesCaReport::fresh(c,c.end) && !HesCaReport::fresh(c,c.end-1) &&
           !HesCaReport::fresh(c,c.end+2000000000));
    auto costWord=[&](unsigned j){ assert(costPacket(0x1000+(j<<9)+c.words[j])==-1); };
    clockMs=68;
    for(unsigned j=0;j<16;j++)if(j!=3)costWord(j);
    assert(!mark[0]);
    for(unsigned j=0;j<16;j++){pid=j<3?1:2;costWord(j);}
    assert(!mark[0]);pid=1;
    for(unsigned j=0;j<16;j++)costWord(j);
    assert(!strcmp(mark,"MARK DPU CA 210 8 88 2 2 68 4 0 0 0 0 0 4 32 61"));mark[0]=0;
    const unsigned extra[4]={320,50,6,4};
    auto wcWord=[&](unsigned j){
        const uint16_t v=j<16?c.words[j]:extra[j-16];
        assert(wcPacket(0x800+(j<<9)+v)==-1);
    };
    for(unsigned j=0;j<20;j++)if(j!=15)wcWord(j);
    assert(!mark[0]);
    for(unsigned j=0;j<20;j++)wcWord(j);
    assert(!strcmp(mark,"MARK DPU CA 210 8 88 2 2 68 4 0 0 0 0 0 4 32 61 w20186540"));mark[0]=0;
    for(unsigned j=0;j<22;j++){
        const unsigned v=j<16?c.words[j]:j<20?extra[j-16]:j==20?50:4;
        assert(readyPacket(0x400+(j<<9)+v)==-1);
    }
    assert(!strcmp(mark,"MARK DPU CA 210 8 88 2 2 68 4 0 0 0 0 0 4 32 61 t832020186540"));mark[0]=0;
    const unsigned suffix[]={50,4,54,48,2,1,5};
    for(unsigned pass=0;pass<2;++pass){
        for(unsigned j=0;j<27;j++){
            if(pass==0 && j==23) continue;
            const unsigned v=j<16?c.words[j]:j<20?extra[j-16]:suffix[j-20];
            const unsigned tag=j<22?0x400+(j<<9):0x6800+((j-22)<<9);
            assert(poolPacket(tag+v)==-1);
        }
        if(!pass)assert(!mark[0]);
    }
    assert(!strcmp(mark,"MARK DPU CA 210 p868010091008.800000000000.80619500c232.202180d80832 g5"));mark[0]=0;
    auto push=[](unsigned i,unsigned v){note.words[i/2]|=v<<(16*(i%2));};
    for(unsigned j=0;j<27;j++)
        push(j,j<16?c.words[j]:j<20?extra[j-16]:suffix[j-20]);
    push(27,1);push(39,2);
    assert(!packedNote());
    assert(!strcmp(mark,"MARK DPU CA 210 p868010091008.800000000000.80619500c232.202180d80832 a205"));mark[0]=0;
    HesCaWake asks{};
    uint16_t wake[5]{};
    asks.write(1000000,3000000,wake);
    assert(!wake[4] && wake[0]==511 && wake[3]==511);
    asks.ask(1250000,0.0025001);
    asks.ask(2250000,0.0032501);
    asks.write(1000000,3000000,wake);
    assert(wake[0]==1 && wake[1]==6 && wake[2]==5 && wake[3]==9 && wake[4]==2);
    for(unsigned j=0;j<5;++j)push(44+j,wake[j]);
    asks.write(1500000,3000000,wake);
    assert(wake[0]==511 && !wake[4]);
    push(49,1);push(50,1);push(52,1);push(55,2);push(56,1);
    note.count=29;
    assert(!packedNote());
    assert(!strcmp(mark,"MARK DPU CA 210 qIARCQAohAAAAAAAAgAyIMAVGGgAygA2AGCIAFIAAIAGoAJQABIAAIAAAACIA"));mark[0]=0;
    push(57,1);assert(packedNote()==-2);
    note.words[28]&=0xffff;
    note.count=30;push(58,9);
    assert(!packedNote());
    assert(!strcmp(mark,"MARK DPU CA 210 rIARCQAohAAAAAAAAgAyIMAVGGgAygA2AGCIAFIAAIAGoAJQABIAAIAAAACIAAIB"));mark[0]=0;
    push(59,1);assert(packedNote()==-2);
    note.count=31;assert(packedNote()==-2);
    for(unsigned j=22;j<30;++j)note.words[j]=0;
    note.count=20;
    assert(packedNote(true)==-1);
    renderServer=false;assert(packedNote()==-1);renderServer=true;
    --note.count;assert(packedNote()==-2);++note.count;
    note.words[19]|=4u<<16;assert(packedNote()==-2);
    note.words[19]=1u<<16;
    note.words[0]=512;assert(packedNote()==-2 && !mark[0]);
    note.words[0]=0;push(29,511);push(37,69);
    assert(!packedNote() && strstr(mark," 1ff/0 0/0 0/0 0/0 45/0"));mark[0]=0;
    note.count=21;push(40,9);push(41,16);
    assert(!packedNote() && strstr(mark," 1ff/0 0/0 0/0 0/0 45/0 l9/10"));mark[0]=0;
    note.count=22;push(42,12);push(43,7);
    assert(!packedNote() && strstr(mark," l9/10 jc/7"));mark[0]=0;
    note.count=30;push(59,511);push(39,4);
    assert(!packedNote() && strstr(mark," l9/10 jc/7 c1ff") && strlen(mark)<96);mark[0]=0;
    note.words[19]=13u<<16;
    assert(!packedNote() && strstr(mark," l9/10 rc/7 c1ff") && strlen(mark)<96);mark[0]=0;
    {
        auto old=note;note={};note.count=30;
        push(39,29);push(0,511);push(1,511);push(2,511);push(3,31);push(8,4);push(13,1);
        assert(!packedNote() && strstr(mark,"MARK DPU WK31 ") &&
               strstr(ubwcMark," ffffffff/0/4/200"));
        mark[0]=ubwcMark[0]=0;
        push(16,1);assert(packedNote()==-2);note.words[8]=0;
        note.words[19]=45u<<16;
        push(16,9);push(20,511);push(21,511);push(22,511);push(23,31);
        assert(!packedNote() && strstr(ubwcMark," ffffffff/0/4/200/9/ffffffff"));
        mark[0]=ubwcMark[0]=0;
        push(24,1);assert(packedNote()==-2);note.words[12]=0;
        push(19,32);assert(packedNote()==-2);note.words[9]=0;
        push(7,32);assert(packedNote()==-2);
        note=old;
    }
    note.words[19]=9u<<16;assert(packedNote()==-2);
    note.words[19]=13u<<16;
    note.words[22]=1;assert(packedNote()==-2);note.words[22]=0;
    note.count=22;assert(packedNote()==-2);note.words[19]=1u<<16;note.words[29]=0;
    note.words[21]|=512u<<16;assert(packedNote()==-2);note.words[21]=0;
    note.count=23;assert(packedNote()==-2);note.count=21;
    note.words[20]|=512u;assert(packedNote()==-2);note.words[20]=0;
    note.words[19]=2u<<16;
    assert(packedNote()==-2);note.count=20;
    clockMs=2066;
    assert(!packedNote() && !mark[0]);
    for(unsigned j=0;j<16;j++)costWord(j);
    assert(!mark[0]);clockMs=0;
    HesUpdateTime update{};
    update.finish(1000000,5000000,5500000,6000000);
    assert(!update.pending);
    update.finish(40000000,50000000,52000000,53000000);
    auto stamp=update.pending.load();
    assert((stamp>>36)==424 && ((stamp>>27)&511)==136);
    assert(((stamp>>18)&511)==40 && ((stamp>>9)&511)==8 && (stamp&511)==4);
    assert(update.fresh(stamp,53000000) && !update.fresh(stamp,2053000000));
    auto send=[&](unsigned i){
        assert(packet(unsigned(0x1000+(i<<9)+((stamp>>(i*9))&511)))==-1);
    };
    clockMs=60;
    for(unsigned i=0;i<6;++i){if(i!=2)send(i);}
    assert(!mark[0]);
    for(unsigned i=0;i<6;++i){pid=(i==2)?2:1;send(i);}
    assert(!mark[0]);
    renderServer=false;
    for(unsigned i=0;i<6;++i)send(i);
    assert(!mark[0]);
    renderServer=true;
    for(unsigned i=0;i<6;++i)send(i);
    assert(!strcmp(mark,"MARK DPU CA 1a8 88 28 8 4"));mark[0]=0;
    clockMs=2053;
    for(unsigned i=0;i<6;++i)send(i);
    assert(!mark[0]);
    // Cross the 18-bit time fragment boundary in transit.
    clockMs=32770;
    stamp=(262140ull<<36)|(stamp&((1ull<<36)-1));
    for(unsigned i=0;i<6;++i)send(i);
    assert(!strcmp(mark,"MARK DPU CA 3fffc 88 28 8 4"));mark[0]=0;
    stamp=update.pending;
    clockMs=0;
    update.finish(55000000,77000000,78000000,79000000);
    assert(update.pending==stamp);
    update.finish(120000000,110000000,140000000,150000000);
    assert(update.pending==stamp);
    HesClickGpu trace{};
    const unsigned ms=24000;
    unsigned info[8]{};
    assert(!trace.read(ms,ms,2*ms,info));
    auto x=trace.post(ms,7,true);
    auto y=trace.post(6*ms,11,false);
    trace.retire(x,10*ms,192,6*19200,true);
    trace.retire(y,16*ms,384,5*19200,true);
    auto z=trace.post(20*ms,14,true);
    assert(trace.read(4*ms,19*ms,23*ms,info));
    assert(info[0]==3000 && info[1]==4000 && info[2]==1 && info[3]==1);
    assert(info[4]==576 && info[5]==6*19200 && info[6]==5*19200 && info[7]==0x31);
    trace.retire(z,24*ms,0,3*19200,false);
    assert(trace.read(17*ms,21*ms,25*ms,info) && info[0]==3000 && info[1]==4000);
    assert(info[7]==0x104);
    trace.retire(trace.post(26*ms,13,true),28*ms,192,19200,true);
    assert(trace.read(25*ms,27*ms,29*ms,info) && info[2]==1 && !info[3] && info[7]==64);
    for(unsigned i=30;i<180;i++)trace.retire(trace.post(i*ms,11,true),(i+1)*ms,200,500,true);
    assert(!trace.read(4*ms,19*ms,23*ms,info));
    assert(trace.read(159*ms,170*ms,179*ms,info) && info[0]==0 && info[1]==0 && info[2]==20);
    trace.begin();
    assert(!trace.read(159*ms,170*ms,179*ms,info));
    trace.finish();
    HesGpuTimes t{};
    uint32_t q[1024]{};
    auto put=[&](unsigned i,uint64_t v){q[(1020+i)&1023]=uint32_t(v);q[(1021+i)&1023]=v>>32;};
    auto word=[&](unsigned i){assert(i<15);return q[(1020+i)&1023];};
    auto complete=[&](unsigned ts,unsigned ms,unsigned runtime){
        clockMs=ms;
        const uint64_t end=(1ull<<33)+ms*19200ull;
        put(4,end-(runtime+3)*19200);put(6,end-(runtime+1)*19200);
        put(8,end-19200);put(10,end);
        t.retire(ts,15,word);
    };
    char line[96];
    t.desktop=true;t.post(1,0x507);complete(1,1000,10);
    assert(!t.window(line,sizeof line,0,0,0));
    t.post(2,0x507);t.post(3,0x70b);t.post(4,0x90e);
    complete(2,2500,20);complete(3,3000,14);complete(4,5000,8);
    complete(4,5000,8); // Duplicate
    t.desktop=false;t.post(5,0x507);complete(5,5000,20);
    t.desktop=true;t.post(6,0x90e);
    t.retire(6,4,[](unsigned)->unsigned{assert(false);return 0;});
    t.post(7,0x90e);put(6,~0ull);t.retire(7,15,word);
    assert(t.window(line,sizeof line,1000,5000,192));puts(line);
    t.post(8,0x90e);complete(8,9000,8);clockMs=13000;
    t.post(9,0x90e);t.retire(9,15,word);
    assert(t.window(line,sizeof line,5000,9000,191));puts(line);
    t.seq=1;assert(!t.window(line,sizeof line,9000,13000,100));
    t.seq=2;assert(!t.window(line,sizeof line,13000,17000,100));
    HesGpuTimes cost{};
    auto measure=[&](uint64_t ms,unsigned us,unsigned level=7){
        cost.observeCost(ms*24000,ms*19200,us*96/5,level);
        return cost.pressure/24000;
    };
    assert(!measure(100,5000) && !measure(111,5000) && !measure(122,5000));
    assert(!cost.singleCost);
    assert(!measure(601,4500) && !measure(610,2100) && measure(620,5000)==620);
    assert(measure(630,3250,14)==630);
    assert(!measure(700,6000)); // stale
    assert(measure(710,7000)==710);
    assert(!measure(720,6000,0));
    assert(!cost.singleCost);
    assert(!measure(730,5000) && measure(740,4500)==740);
    assert(!measure(700,7000) && !cost.calibrated);
    cost.observeCost(1200*24000,701*19200,100000,14);
    assert(!cost.calibrated && !cost.pressure);
    for(unsigned hz: {60u,120u,165u}){
        activeHz=hz;
        cost={};
        assert(!measure(100,3600) && !measure(601,3272));
        assert(!measure(610,3273));
        assert(cost.singleCost==(hz==165?610u*24000:0u));
        assert(measure(620,3273)==(hz==165?620u:0u));
        assert(!measure(700,2363,14) && !measure(710,2364,14));
        assert(measure(720,2364,14)==(hz==165?720u:0u));
    }
}
'''
    with tempfile.TemporaryDirectory() as folder:
        exe=Path(folder)/'times'
        subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                        '-I',str(here.parent/'gpu'),'-x','c++','-','-o',str(exe)],
                       input=source,text=True,check=True)
        first,second=subprocess.check_output([exe],text=True).splitlines()
    assert parser['gpu_run'](first)==('RUN ms=1000..5000 frames=192 WS_timed=3/5 clock_kHz=19200 '
        'mean_us RB_to_SOP=2000 SOP_to_EOP=14000 EOP_to_GMU=1000 ack_le422=1@20000 ack646=1@14000 ack902=1@8000')
    assert 'raw_ticks' in parser['gpu_run'](second)
    assert not parser['gpu_run'](first.rsplit(' ',1)[0])
    assert not parser['gpu_run'](first.replace('5/3','2/3'))
    assert list(parser['pipeline_windows']([(1,dict(display_mark=first))]))==[parser['gpu_run'](first)]

check_gpu_times()
sample29='MARK DPU CA 210 8 88 2 2 68 4 0 0 0 0 0 4 32 61 w20186540'
end29,fields29=parser['ca_fields'](sample29)
assert fields29[14:]==(320,50,6,4)
assert 'WC/regular_MiB=25/3 reset_fill_us=1000' in parser['ca_text'](end29,fields29)
assert not parser['ca_fields'](sample29.replace('20186540','28186540'))
assert not parser['ca_fields'](sample29.replace('20186540','20186500'))


sample30=sample29.split(' w')[0]+f' t{((4<<45)|(50<<36)|0x20186540):x}'
end30,fields30=parser['ca_fields'](sample30)
assert end30==end29 and fields30==fields29+(50,4)
assert 'ready_MiB=25 texture_alloc_us=1000' in parser['ca_text'](end30,fields30)
assert not parser['ca_fields'](sample30.split(' t')[0]+' t40000000000000')
sample31='MARK DPU CA 210 p868010091008.800000000000.80619500c232.202180d80832'
end31,fields31=parser['ca_fields'](sample31)
assert end31==end30 and fields31==fields30+(54,48,2,1)
assert 'gpu_reuse/new_MiB=27/24 BO_alloc/GPU_map_us=500/250' in parser['ca_text'](end31,fields31)
end_gap,gap_fields=parser['ca_fields'](sample31+' g5')
assert end_gap==end31 and gap_fields[:-1]==fields31
assert 'gap_main_cpu_us=1250 gap_off_cpu_est_us=750' in parser['ca_text'](end_gap,gap_fields)
assert 'gap_main_cpu_us=unknown' in parser['ca_text'](*parser['ca_fields'](sample31+' g1ff'))
for extra,tail in [('205',(1,0)),('40005',(0,1))]:
    end,note=parser['ca_fields'](sample31+' a'+extra)
    assert end==end31 and note==gap_fields+tail
    assert 'alloc_lock/CPU_map_us='+('/'.join(str(x*250) for x in tail)) in parser['ca_text'](end,note)
timed='MARK DPU CA 210 qIARCQAohAAAAAAAAgAyIMAVGGgAygA2AGCIAFIAAIAGoAJQABIAAIAAAACIA'
end,fields=parser['ca_fields'](timed)
assert end==end31 and fields==gap_fields+(1,0,1,6,5,9,2,1,1,0,1,0,0,2,1)
assert 'drain_main_cpu/condition_us=250/250' in parser['ca_text'](end,fields)
assert 'first_ask/due/last_ask/due_from_previous_us=250/1500/1250/2250' in parser['ca_text'](end,fields)
views=timed.replace(' q',' r')+'AIB'
assert parser['ca_fields'](views)==(end,fields+(0,9))
assert 'CPU_view_us=0 CPU_views=1 CPU_layouts=linear' in parser['ca_text'](end,fields+(0,9))
assert 'linear_updates=1' in '\n'.join(parser['ca_breakdown']([(1,dict(display_mark=views))]))
for bad in (views[:-1],views+'A',views[:-3]+'AIA',views[:-3]+'BIB',timed+'AIB'):
    assert not parser['ca_fields'](bad)
for bad in (timed[:-1],timed+'_',timed[:-1]+'+',timed.replace('IARCQA','IARAAA'),timed.replace('AGoAJ','AG4BJ')):
    assert not parser['ca_fields'](bad)
sample=(1,dict(display_mark=timed))
summary=list(parser['ca_breakdown']([sample,sample,(2,None)]))
assert 'received=1 ambiguous=0' in summary[0] and 'encode_ge10ms samples=1' in summary[1]
assert 'mean_ms encode=34.00 drain=0.50' in summary[2]
assert 'received=0 ambiguous=1' in next(parser['ca_breakdown']([sample,(1,dict(display_mark=sample31+' a205'))]))
for bad in (' g200',' g1fe',' g5 g5',' g-1',' a8000000',' a1fe',' a8005',' g5 a1'):
    assert not parser['ca_fields'](sample31+bad)
assert not parser['ca_fields'](sample31.rsplit('.',1)[0])
assert not parser['ca_fields'](sample31.rsplit('.',1)[0]+'.40000000000000')
for version in (28,29,30,31):
    assert parser['gpu_work'](f'MARK DPU WK{version} 35 1/2 3/4 5/6 7/8 9/a')

def check_display_queue():
    # Frame records must not disrupt adjacency in the critical stream.
    groups=[(0x3000000b,"MARK VM4K before"),(0x10000001,"MARK DPU CA 210 8 88 2 2 68 4 0 0 0 0 0 4 32 61"),
            (0x10000002,"MARK DPU DRAG 2"),(0x10000003,"MARK DVFS spoof"),
            (0x10000004,"MARK DPU WK31 10 0/0 0/0 0/0 0/0 0/0 l0/0 j0/0"),
            (0x10000005,"MARK GMU CHAIN 200 1/1/1/1/1/1/1"),
            (0x10000006,"MARK GMU STEP ms=1010 active=2 ack826=6 open=1"),
            (0x10000007,"MARK GUI exec ms=1000 pid=15 Apps"),
            (0x10000008,"MARK GMU ROOM ws=0 calls=0 busy=0 try=0 back=0"),
            (0x3000000c,"MARK VM4K after")]
    chunks=[]
    for key,message in groups:
        data=message.encode().ljust(96,b'\0')
        for i in range(4):
            seq=len(chunks)+1
            chunks.append(dict(seq=seq,tick=seq*3,event=key,part=i,
                               chunk=data[i*24:(i+1)*24].hex()))
    with tempfile.TemporaryDirectory() as td:
        path=Path(td)
        (path/'raw.jsonl').write_text(json.dumps(dict(entry=11,unix_ns=1000000000,ep0=chunks))+'\n')
        rows=parser['watch']['read'](path)[11]
        packets=[p for _,p in rows if p and 'display_mark' in p]
        assert [p.get('frame_id') for p in packets]==[None,1,2,4,None]
        assert [p.get('critical_id') for p in packets]==[11,None,None,None,12]
        assert [p.get('frame_id') for _,p in rows if p and 'perf_mark' in p]==[5,6]
        assert [p.get('frame_id') for _,p in rows if p and 'launch_mark' in p and 'Apps' in p['launch_mark']]==[7]
        assert parser['ca_fields'](packets[1]['display_mark'])[0]==66000


check_display_queue()
# Exercise the actual display rewriter without running the archive builder.
archive = here.parent/'display/archive.py'
node, = [f for f in ast.parse(archive.read_text()).body
         if isinstance(f,ast.FunctionDef) and f.name=='cpu_only']
scope = dict(os=os,re=re)
exec(compile(ast.Module(body=[node],type_ignores=[]),str(archive),'exec'),scope)
rewrite = scope['cpu_only']
assert rewrite(header) == header
for name in ('native_adreno_surface_fence','native_adreno_fences_detail',
             'native_adreno_ring_done_lockfree','native_gpu_trace_record'):
    assert rewrite('&'+name)==f'static_cast<decltype(&{name})>(nullptr)'
    assert rewrite('&'+name+'_count[1]')=='&'+name+'_count[1]'
if len(sys.argv) > 1:
    product = Path(sys.argv[1]).read_text()
    assert product.count(header) == 1
    cpu = product.index('hes_dpu_submit(scan)')
    assert cpu < product.index('hesFlow.offer(',cpu) < product.index('recordWork(true);')
    if '#define HES_GUARDED_SCANOUT 1' in product:
        direct = product.index('if(hes_dpu_borrow(surface,memory,hesLeaseTimer,&sourceId))')
        assert direct < product.index('hesFlow.offer(') < product.index('IOMemoryMap *source=memory->map(')
    assert product.index('traceId(request)!=job.seq') < product.index('hesFlow.confirm(')
    assert 'if(state>0)hesFlow.confirm(job.seq,confirmed,validatedCount());' in product
    assert 'if(primary && (!confirmedTime || hesFlow.last!=confirmedTime))hesFlow.reset();' in product

src = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t*125/3;}
static unsigned lines;
static void hes_record(const char *s){assert(strlen(s)<96);puts(s);++lines;}
''' + header + r'''
volatile uint64_t native_adreno_cache_stats[5],native_adreno_maint_phase[8][2];
volatile uint64_t native_adreno_obs3_stats[2][26],native_adreno_maint_kind[8][3],native_adreno_maint_walk[8];
volatile uint32_t native_adreno_io_coherent,native_adreno_owned_coherent;
volatile unsigned hes_ws_submit_ok;
unsigned hes_dpu_counts[7];
#ifdef HES_ASYNC_GMU
uint64_t hes_async_stats[13];
uint64_t hes_hfi_stats[4];
unsigned hes_hfi_sequence;
unsigned hes_gmu_worker_stats[4];
#ifdef HES_RETIRE_VOTES
unsigned hes_retire_votes[5];
#ifdef HES_ASYNC_CLIENT
unsigned hes_client_async_issued;
#endif
#endif
#endif
constexpr uint64_t ms=24000;
int main(){
    auto &s=hesFlow;
    // 100 x 40 ms. Every other request is already queued on confirmation.
    auto step=[&](uint64_t seq,uint64_t t,unsigned rate,unsigned id){
        s.offer(seq,t-(seq%2?28:42)*ms,t-19*ms,t-7*ms,id,rate);
        native_adreno_cache_stats[0]+=6*ms;
        native_adreno_cache_stats[1]+=32768;
        native_adreno_maint_phase[3][1]+=12;
        native_adreno_maint_phase[5][1]+=20;
        ++hes_ws_submit_ok;
        hes_dpu_counts[1]+=4;
#ifdef HES_ASYNC_GMU
        const uint64_t d[]={2,2,1,4*ms,2*ms,3*ms,2,ms,ms/2,24,21,18,ms};
        for(unsigned i=0;i<13;++i)hes_async_stats[i]+=d[i];
        ++hes_gmu_worker_stats[seq%4];
        hes_hfi_stats[0]+=2;
        hes_hfi_stats[1]+=3*ms;
        hes_hfi_stats[2]+=ms;
        ++hes_hfi_stats[3];
#ifdef HES_RETIRE_VOTES
        ++hes_retire_votes[1];++hes_retire_votes[2];
#ifdef HES_ASYNC_CLIENT
        ++hes_client_async_issued;
#endif
        if(seq%4==0)++hes_retire_votes[4];
#endif
#endif
#ifdef HES_ASYNC_CLIENT
        s.source(!id,seq%4==0);
#endif
        s.confirm(seq,t,seq%2?2:1);
    };
    for(unsigned i=0;i<=100;++i)step(i+1,(1000+40*i)*ms,120,1+i/2);
    assert(lines==2 && s.n==0 && s.last==5000*ms);
    // A renderer stall and a change in target rate both break a window.
    step(102,5501*ms,120,0);assert(!s.n);
    step(103,5541*ms,120,1);assert(s.n==1 && !s.paired);
    step(104,5581*ms,60,1);assert(!s.n);
    step(105,5581*ms,60,1);assert(!s.n);
    step(106,5601*ms,60,1);assert(s.n==1 && s.slow==0);
    step(107,5652*ms,60,1);assert(s.n==2 && s.slow==1);
    s.offer(108,5652*ms,5662*ms,5670*ms,1,60);
    s.confirm(109,5680*ms,1);assert(!s.last);
    for(unsigned i=0;i<6;++i){
        s.offer(1,1,3,7,1,120);
        if(i==0)s.pending.validated=0;
        if(i==1)s.pending.validated=4;
        if(i==2)s.pending.begin=8;
        if(i==3)s.pending.programmed=10;
        if(i==4)s.pending.hz=0;
        s.confirm(1,9,i==5?0:1);assert(!s.last);
    }
    // A reset of the concurrent global counters invalidates only LOAD.
    for(unsigned i=0;i<=100;++i){
        if(i==100)native_adreno_cache_stats[0]=0;
        step(i+1,(6000+40*i)*ms,120,1);
    }
    assert(lines==3);
#ifdef HES_ASYNC_CLIENT
    assert(!s.within10 && !s.run10 && !s.best10);
    uint64_t now=10000*ms;
    const unsigned gaps[]={9,10,11,10,9,10,11};
    for(unsigned elapsed:gaps){
        now+=elapsed*ms;
        s.offer(now,now-8*ms,now-7*ms,now-6*ms,1,120);
        s.source(false,true);
        s.confirm(now,now,1);
    }
    assert(s.within10==5 && !s.run10 && s.best10==3);
    s.reset();assert(!s.within10 && !s.run10 && !s.best10);
    // Exact 120 Hz in the 24 MHz timebase. Check the entire reporting
    // path, including start after reset and carry at the window boundary.
    for(unsigned i=0;i<=480;++i){
        now=20000*ms+i*200000ull;
        s.offer(i+1,now-8*ms,now-7*ms,now-6*ms,1,120);
        s.source(false,true);
        s.confirm(i+1,now,1);
    }
    assert(!s.n && !s.run10 && !s.best10 && s.last==24000*ms);
#endif
}
'''
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory)/'flow'
    subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-x','c++','-','-o',str(exe)], input=src, text=True, check=True)
    a,b,c = subprocess.check_output([exe], text=True).splitlines()
    deferred=src.replace('lines==3','lines==7').replace('lines==2','lines==4')
    subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-DHES_ASYNC_GMU',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-x','c++','-','-o',str(exe)], input=deferred, text=True, check=True)
    d,e,f,nap,g,h,unused = subprocess.check_output([exe], text=True).splitlines()
    # The daily build keeps all cadence and completion markers, but no
    # diagnostic-only OBS3/KIND/WALK snapshots.
    render=runpy.run_path(str(here.parent/'display/fast_present.py'))['frame_flow_header']
    env=dict(HES_DAILY='1',HES_BALDUR_DESKTOP='1',HES_ASYNC_GMU='1',HES_GUARDED_SCANOUT='1')
    for key,val in (('HES_GMU_YIELD','1'),('HES_GUARDED_SCANOUT','0')):
        assert '#define HES_ASYNC_CLIENT' not in render({**env,key:val})
    for key,val in (('HES_BALDUR_DVFS','1'),('HES_DAILY','0'),('HES_ASYNC_GMU','0')):
        assert '#define HES_RETIRE_VOTES' not in render({**env,key:val})
    subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-x','c++','-','-o',str(exe)],
                   input=deferred.replace(header,render(env)), text=True, check=True)
    daily=subprocess.check_output([exe], text=True).splitlines()
    timing=' j64/64/9c40 d64/4b s0/0'  # 100 confirmed direct frames, 75 BGRA8
    assert daily[:4]==[d+timing,e+' g0/64/64/0/19 c64',f+' ic8/5dc/1f4/64',nap]
    assert daily[4]==g+timing and daily[6]==unused
    assert daily[5].split(' i')[0]==h
    assert parser['frame_tail'](daily[0]).endswith(
        ' direct=100 A2D=0 BGRA8=75 RGBA16F=25 le10ms=0/100 longest_le10ms_run=0')
    assert parser['flow_window'](daily[7])[:4]==(20000,24000,480,120)
    assert parser['frame_tail'](daily[7]).endswith(' le10ms=480/480 longest_le10ms_run=480')
    vote=src.split('int main(){')[0]+r'''
uint64_t hes_gpu_frame_stamp,hes_press_tick,hes_drag_tick;
uint64_t releaseTick;
extern "C" uint64_t hes_cpu_click_tick(){return releaseTick;}
extern "C" uint64_t hes_click_system(uint64_t up,unsigned *v,uint64_t *before){
    assert(up==releaseTick);
    if(before)for(unsigned i=0;i<3;i++)before[i]=0;
    v[0]=60;v[1]=4;v[2]=11;v[3]=6;v[4]=21;return 0;
}
extern "C" bool hes_click_gpu(uint64_t from,uint64_t valid,uint64_t to,unsigned *info){
    assert(from<=valid && valid<=to);
    info[0]=1000;info[1]=2000;info[2]=1;info[4]=192;info[5]=19200;info[7]=2;
    return true;
}
unsigned hes_gpu_frame_samples,hes_drag_epoch;
int main(){
    auto &s=hesFlow;
    uint64_t now=1000*ms;
    auto frame=[&](unsigned elapsed=20,unsigned work=5,unsigned wait=4,unsigned done=1,
                   unsigned rate=120,bool ready=false,bool retried=false){
        now+=elapsed*ms;
        s.offer(now,ready?now-elapsed*ms:now-8*ms,now-6*ms,now-5*ms,5,rate);
        s.pending.waitedForProducer=retried;
        hes_async_stats[0]+=done;
        hes_async_stats[1]+=done;
        hes_async_stats[3]+=work*ms;
        hes_async_stats[5]+=wait*ms;
        hes_async_stats[6]+=done;
        hes_async_stats[9]+=done;
        ++hes_ws_submit_ok;
        s.confirm(now,now,1);
    };
    frame();
    for(unsigned i=0;i<200;++i){
        frame();
        assert((i<2)?!hes_gpu_frame_stamp:hes_gpu_frame_stamp==now);
        if(i>=2)++hes_gpu_frame_samples;
    }
    assert(lines==5 && !s.n && s.streak==3 && hes_gpu_frame_stamp==now);
    frame();
    assert(s.renewals==1 && hes_gpu_frame_stamp==now);
    s.reset();
    assert(!hes_gpu_frame_stamp);
    for(unsigned bad=0;bad<14;++bad){
        frame();frame();frame();assert(!hes_gpu_frame_stamp);
        switch(bad){
            case 0:frame(20,5,4,0);break;
            case 1:frame(20,5,4,5);break;
            case 2:frame(20,3);break;
            case 3:frame(20,5,2);break;
            case 4:frame(20,21);break;
            case 5:frame(20,5,41);break;
            case 6:frame(12);break;
            case 7:frame(46,11);break;
            case 8:frame(40);break;
            case 9:frame(20,5,4,1,60);break;
            case 10:frame(20,5,4,1,120,true);break;
            case 11:hes_async_stats[1]=0;frame();break;
            case 12:hes_async_stats[3]=0;frame();break;
            case 13:s.offer(7,1,2,3,1,120);s.confirm(8,now,1);break;
        }
        assert(!s.streak && !hes_gpu_frame_stamp);
        s.reset();
    }
    // The swap was queued before the previous latch, but its producer
    // was still working. The same queue without a retry is tested above.
    frame();
    frame(20,25,8,2,120,true,true);
    frame(20,12,9,1,120,true,true);
    assert(!hes_gpu_frame_stamp && s.streak==2);
    frame(20,15,10,1,120,true,true);
    assert(hes_gpu_frame_stamp==now && s.renewals==1);
    frame(20,41,10,2,120,true,true);assert(!s.streak);
    frame(20,21,10,1,120,true,true);assert(!s.streak);
    frame(20,15,2,1,120,true,true);assert(!s.streak);
    s.reset();
    frame();frame(20,4,3);frame(45,9,3,4);frame(13,4,3,1);
    assert(hes_gpu_frame_stamp==now);
    frame(501);assert(!s.streak && !hes_gpu_frame_stamp);
    // 319282..323282 ms on SW27k6: 74 ms intervals, ~47 ms waiting.
    frame();frame(74,47,47);frame(74,47,47);frame(74,47,47);
    assert(hes_gpu_frame_stamp==now);
    for(unsigned bad=0;bad<5;++bad){
        s.reset();frame();frame(90,45,45);frame(90,45,45);
        if(bad==0)frame(74,36,47);
        if(bad==1)frame(74,47,36);
        if(bad==2)frame(91,65,65);
        if(bad==3)frame(74,47,47,1,60);
        if(bad==4)frame(74,47,47,1,120,true);
        assert(!s.streak && !hes_gpu_frame_stamp);
    }
    s.reset();
    for(unsigned i=0;i<5000;++i){
        frame(9+i%3,5);
        assert(!hes_gpu_frame_stamp);
    }
    s.reset();
    hes_press_tick=1000*ms;
    s.offer(1,1030*ms,1035*ms,1036*ms,7,120);
    s.pending.waitedForProducer=true;
    hes_press_tick=0;
    s.confirm(1,1040*ms,1);
    hes_press_tick=1100*ms;
    s.offer(2,1095*ms,1097*ms,1101*ms,7,120);
    s.confirm(2,1130*ms,1);
    s.reset();
    hes_press_tick=0;
    now=3000*ms;
    for(unsigned i=0;i<=400;i++){
        if(i<=60 || i>=120)hes_drag_tick=now+9*ms;
        if(i==160)++hes_drag_epoch;
        frame(10,5,4,1,165);
    }
    s.reset();
    for(unsigned i=0;i<=400;i++){
        unsigned delta=i%2?8:12;
        hes_drag_tick=now+(delta-1)*ms;
        frame(delta,5,4,1,165);
    }
    s.reset();
    releaseTick=now+4*ms;
    frame(10,5,4,1,165); // validated before release
    frame(14,5,4,1,165);
    for(unsigned i=0;i<12;i++)frame(i==3?16:10,5,4,1,165);
    releaseTick=now+1;
    frame(300,5,4,1,165); // idle gap, no burst
    for(unsigned i=0;i<12;i++)frame(10,5,4,1,165);
}
'''
    subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-DHES_ASYNC_GMU','-DHES_FRAME_VOTE','-DHES_TAP_FLOW','-DHES_CLICK_TIMING','-DHES_CLICK_DETAIL','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-x','c++','-','-o',str(exe)],
                   input=vote,text=True,check=True)
    results=subprocess.check_output([exe],text=True).splitlines()
    assert [r for r in results if 'DPU TAP' in r]==['MARK DPU TAP 3e8 7530 1388 3e8 fa0 2','MARK DPU TAP 44c 0 0 3e8 7148 1']
    drags=[line for line in results if line.startswith('MARK DPU DRAG ')]
    click,=[line for line in results if line.startswith('MARK DPU CLICK ')]
    assert len([line for line in results if line.startswith('MARK DPU PATH ')])==2
    assert len([line for line in results if line.startswith('MARK DPU TASK ')])==2
    marks=[line for line in results if line.startswith(('MARK DPU PATH ','MARK DPU TASK ','MARK DPU CLICK '))]
    def decode_clicks(items):
        return list(parser['click_intervals'](enumerate(dict(display_mark=m) for m in items)))
    decoded_clicks=decode_clicks(marks)
    assert len(decoded_clicks)==4 and decoded_clicks==decode_clicks(marks[::-1]+marks)
    assert 'frame=0 ' in decoded_clicks[1] and 'UFS_cmd/pages=2/10' in decoded_clicks[1]
    assert 'frame=4 ' in decoded_clicks[2] and 'UFS_cmd/pages=0/0' in decoded_clicks[2]
    assert 'no_job_us=1000/2000 retired_WS/app=1/0 queue/WS/app_us=10/1000/0' in decoded_clicks[1]
    assert decoded_clicks[3].endswith('next_gt10ms=1/8 next_latches/s=93.02')
    assert not decode_clicks([s for s in marks if 'CLICK' not in s])
    assert len(decode_clicks([click]+[s+' 0' for s in marks]))==2
    m=next(s for s in marks if 'TASK' in s)
    up=int(m.split()[3],16)
    stamp=((up+15000)//1000&65535)<<48
    policy=stamp | (5<<44) | (2250<<31) | (1800<<18) | (65<<11) | 610
    body=m.split()
    body[9]=f'{policy:x}'
    near=f'MARK DPU CA {(up+19000)//125:x} 10 11 2 4'
    far=f'MARK DPU CA {(up+130000)//125:x} 10 11 2 4'
    result=decode_clicks([near,click,' '.join(body),far])
    assert 'CPU_MHz=1800/2250 peak_C=61.0 cooling/warm/hot=1/0/0' in result[1]
    assert result[2].endswith('gap/encode/drain/finish_us=4000/4250/500/1000') and len(result)==4
    detail=near+' 10 1 2 1 1 1 2 4 32 61'
    report=decode_clicks([detail,click,m])
    assert 'main_cpu_us=4000 off_cpu_est_us=250' in report[2]
    assert 'resource/import/pipeline/encode/submit/wait/reset_us=250/500/250/250/250/500/1000' in report[2]
    assert 'single_resets=1 avoided_MiB=25 caw/async/blocked/rejected=1/1/0/0' in report[2]
    for bad in (' 1 2',' 1 30 0 0 0 0 0 0 0 0',' 1 0 0 0 0 0 0 0 3 0',' 1 0 0 0 0 0 0 0 0 40'):
        assert not parser['ca_fields'](near+bad)
    assert not any('CPU_MHz' in s for s in decode_clicks([click,m,' '.join(body)]))
    click_line,=parser['pipeline_windows']([(1,{'display_mark':click})])
    assert 'Hz=165 first_us=20000 validation=12000 wait=2000 prepare=1000 confirm=5000 next_gt10ms=1/8 span_us=106000 worst_us=16000 validation=8000' in click_line,click_line
    assert not list(parser['pipeline_windows']([(1,{'display_mark':click+' 0'})]))
    assert len(drags)==2 and ' x' not in drags[0] and ' x' in drags[1]
    drag,detail=parser['pipeline_windows']([(1,{'display_mark':line}) for line in drags])
    assert 'Hz=165 moving_ms=3420.000 frames=342 latches/s=100.00 le10ms=342/342 ge20ms=0' in drag,drag
    assert 'gt10ms=200 programmed_after_period=200/200 slow_validation_us=4000.0 slow_wait_us=2000.0 slow_prepare_us=1000.0 slow_confirm_us=5000.0' in detail,detail
    pressure=results[:5]
    maint_src = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t*125/3;}
static std::vector<std::string> rec;
static void hes_record(const char *s){assert(strlen(s)<96);rec.emplace_back(s);}
''' + header + r'''
volatile uint64_t native_adreno_cache_stats[5],native_adreno_maint_phase[8][2];
volatile uint64_t native_adreno_obs3_stats[2][26],native_adreno_maint_kind[8][3],native_adreno_maint_walk[8];
volatile uint32_t native_adreno_io_coherent,native_adreno_owned_coherent;
volatile unsigned hes_ws_submit_ok;
unsigned hes_dpu_counts[7];
constexpr uint64_t ms=24000;
int main(){
    auto &s=hesFlow;
    uint64_t seq=0,t=1000*ms;
    auto run=[&](unsigned frames){
        for(unsigned i=0;i<frames;++i){
            t+=40*ms;++seq;
            s.offer(seq,t-28*ms,t-19*ms,t-7*ms,1,120);
            ++hes_ws_submit_ok;++hes_dpu_counts[1];
            s.confirm(seq,t,1);
        }
    };
    run(101);
    assert(rec.size()==2 && rec[0].rfind("MARK DPU FLOW ",0)==0 && rec[1].rfind("MARK DPU LOAD ",0)==0);
    rec.clear();
    native_adreno_obs3_stats[0][0]=12;native_adreno_obs3_stats[0][2]=9;
    native_adreno_obs3_stats[0][3]=1;native_adreno_obs3_stats[0][4]=2;
    native_adreno_obs3_stats[0][8]=3;native_adreno_obs3_stats[0][9]=1;native_adreno_obs3_stats[0][11]=4;
    native_adreno_obs3_stats[0][12]=300;native_adreno_obs3_stats[0][13]=200;
    native_adreno_obs3_stats[0][16]=80;native_adreno_obs3_stats[0][17]=50;
    native_adreno_obs3_stats[1][0]=7;native_adreno_obs3_stats[1][2]=6;
    native_adreno_obs3_stats[1][12]=60;native_adreno_obs3_stats[1][13]=55;
    native_adreno_obs3_stats[1][16]=20;native_adreno_obs3_stats[1][17]=18;
    for(unsigned k=0;k<7;++k)native_adreno_maint_kind[k][1]=11*(k+1);
    const uint64_t walk[5]={2,5,9,3,7};
    for(unsigned i=0;i<5;++i)native_adreno_maint_walk[i]=walk[i];
    run(101);
    assert(rec.size()==7);
    assert(rec[0].rfind("MARK DPU FLOW ",0)==0 && rec[1].rfind("MARK DPU LOAD ",0)==0);
    assert(rec[2]=="MARK DPU OBS3 13b0 2350 64 0 c 9 12c c8 50 32");
    assert(rec[3]=="MARK DPU OBS3R 13b0 2350 64 0 1 2 0 0 0 3 1 0 4");
    assert(rec[4]=="MARK DPU OBS3 13b0 2350 64 1 7 6 3c 37 14 12");
    assert(rec[5]=="MARK DPU KIND 13b0 2350 64 b 16 21 2c 37 42 4d");
    assert(rec[6]=="MARK DPU WALK 13b0 2350 64 2 5 9 3 7");
    // Unchanged counters emit no attribution rows.
    rec.clear();
    run(101);
    assert(rec.size()==2 && rec[0].rfind("MARK DPU FLOW ",0)==0 && rec[1].rfind("MARK DPU LOAD ",0)==0);
}
'''
    subprocess.run(['clang++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-x','c++','-','-o',str(exe)], input=maint_src, text=True, check=True)
    subprocess.run([exe], text=True, check=True)


def capture(messages):
    return [(i, dict(critical_id=i, display_mark=msg)) for i,msg in enumerate(messages)]


flow,load,reset = list(phases(capture([a,b,c])))
sample='PRESSURE ms=1020..5020 n=200 slow_gpu_wait=200 window_renewals=198 higher_target_samples=197'
assert list(phases(capture(pressure)))[-1]==sample
assert list(phases(capture(pressure[:3]+pressure[-1:])))[-1]==sample
for i,v in enumerate(('0','0','1','c9','c9','ffff')):
    parts=pressure[-1].split()
    parts[3+i]=v
    assert not any(t.startswith('PRESSURE') for t in phases(capture(pressure[:-1]+[' '.join(parts)])))
assert not any(t.startswith('PRESSURE') for t in phases(capture(
    pressure[:-1]+['MARK DPU CANCEL 1 1 1 0',pressure[-1]])))
assert (d,e,g)==(a,b,c)
irq_report,=parser['hfi_windows'](capture([daily[2]]))
assert 'matched_HFI=200 directly_woken=100 per_edge_us arm_to_IRQ=1500 IRQ_to_verified=500' in irq_report
assert 'IRQ_to_verified=500' in list(paired(capture(daily[:3])))[0]
assert 'GPU_jobs_by_ack_level_3_7_11_other=0/100/100/0 vote_retry_wakes=25' in next(paired(capture(daily[:3])))
assert 'async_client_submits=100' in next(paired(capture(daily[:3])))
assert 'async_client_submits=' not in next(paired(capture([d,e+' g0/64/64/0/19',f])))
assert 'vote_retry_wakes=25' in list(phases(capture(daily[:3])))[1]
assert 'async_client_submits=4' in next(paired(capture([d,e+' g1/0/0/0/0 c4',f])))
for suffix in (' g1/0/0/0/2',' g0/0/0/0/0',' g0/1/0/0',' gffff/1/0/0/1',' c0',' g1/0/0/0/0 c5'):
    assert not list(paired(capture([d,e+suffix,f])))
assert not list(paired(capture([d,'',daily[2]])))
for bad in (' ic9/0/0/0',' ic8/0/0/c9',' ic8/fff/ffffff/64',' ic8/0/1/'):
    assert not list(parser['hfi_windows'](capture([f+bad])))
decoded=list(phases(capture([d,e,f,g,h])))
assert len(decoded)==4 and 'issued=200 done=200 joins=100 wait_calls=200' in decoded[2]
assert 'issue_to_observed=4000 WS_submit=2000 WS_wait=3000 join=1000 WS_lock=500' in decoded[2]
yielded=list(phases(capture([d,e,f,nap,g,h,unused])))
assert len(yielded)==5 and 'WS_pending_checks=2400 sleeps=2100 slice_expiries=1800 waited_us_per_frame=1000' in yielded[3]
assert 'worker_idle=25 worker_pending=25 worker_retired=25 worker_failed=25' in yielded[3]
old=nap.split(' w')[0]
assert 'worker_' not in list(phases(capture([d,e,f,old])))[-1]
for end in (' w0/1/2',' w0/1/2/zz',' w0/1/2/3/4'):
    assert len(list(phases(capture([d,e,f,old+end]))))==3
for value in ('1 3e80 1500 33 1e 1','2 3e80 2900 0 0 1'):
    assert 'prior_two_mean_us=8000.0' in next(phases(capture(['MARK DPU SYNC2 '+value])))
for value in ('0 3e80 1 1 0 1','1 3e80 1 67 0 1','1 3e80 1 1 1f 1','1 3e80 1 1 1'):
    assert not list(phases(capture(['MARK DPU SYNC2 '+value])))
for i,v in enumerate(('1','1','1','0','0','ffffffff','1000001')):
    parts=nap.split()
    parts[i+3]=v
    assert len(list(phases(capture([d,e,f,' '.join(parts)]))))==3
assert list(phases(capture([d,e,f,'',nap])))==decoded[:3]
assert list(phases(capture([d,e,f.replace('c8 c8','c8 c4')])))==[flow,load]
assert list(phases(capture([d,e,h])))==[flow,load]
assert 'FLOW ms=1000..5000 n=100 latches/s=25.00 target_Hz=120' in flow
assert 'to_validation=6000 to_source_start=15000 source_to_program=12000 program_to_confirm=7000' in flow
item,=paired(capture([d,e,f]))
record='MARK DPU RUN 3e8 1388 64 64/64 4b00/9600/0 0/0 0/0 64/9600 4b00'
intervals=parser['frame_intervals']
pressure_only='MARK DPU PRESSURE 1388 2328 190 10 8 50'
for header in (d,e,f,nap,record):
    measured,coverage=intervals(capture([header]))
    assert 'ms=1000..5000 n=100 latches/s=25.00' in measured
    assert 'observed_ms=4000 latches=100' in coverage and 'windows_ge100=0' in coverage
rows=list(intervals(capture([d,e,f,record,record,pressure_only])))
assert len(rows)==3 and rows[-1]=='COVERAGE windows=2 observed_ms=8000 latches=500 latches/s=62.50 windows_ge100=1 conflicted=0'
for conflict in (record.replace('64 64/','65 64/'),pressure_only.replace('1388 2328','1387 2327')):
    result,=intervals(capture([d,conflict]))
    assert 'windows=0' in result and 'conflicted=' in result
for bogus in (pressure_only.replace('190','200'),pressure_only.replace('10 8','10 11'),
              record+' 0',f.replace('c8 c8','c8 c4')):
    assert not list(intervals(capture([bogus])))
assert 'SOP_to_EOP=2000' in next(paired(capture([d,e,f,record])))
assert list(paired(capture([d,e,f,record.replace('64 64/','65 64/')])))==[item]
sequence=capture([d,e,f,'',record])
del sequence[3]
assert list(paired(sequence))==[item]
assert list(paired(capture([d,e,f,d,e,f])))==[item,item]
assert 'latches/s=25.00' in item and 'WS_submits=100 issued=200 done=200' in item
assert 'issue_to_observed=4000 WS_submit=2000 WS_wait=3000' in item
assert 'issued=200 done=197' in next(paired(capture([d,e,f.replace('c8 c8','c8 c5')])))
for seq in ([d,'',e,f],[d,e,'MARK DPU CANCEL 1 1 1 0',f],[d,e,f.replace('c8 c8','c8 c4')],
            [a,e.replace('3e8','3e9'),f],[d,e,h],[d,e,e,f],[d,d+' 1',e,f]):
    assert not list(paired(capture(seq)))
for rows in (capture([d,'',e,f]),capture([d,e,'',f])):
    del rows[1 if not rows[1][1]['display_mark'] else 2]
    assert not list(paired(rows))
assert list(phases(capture([a,'',b])))==[flow]
assert 'already_validated=50 extra_validated=50 same_backing_hint=50/100 intervals_ge50ms=0' in flow
assert 'sync_edges/s=100.00 WS_submits=100 io_coherent=0 owned_requested=0' in load
assert 'cache_us=600000 maintained_KiB=3200 submit_KiB=1200 completion_KiB=2000' in load
assert 'same_backing_hint=100/100' in reset
assert list(phases(capture([a, 'MARK DPU LOST 1 2 3', b]))) == [flow]
assert list(phases(capture([a, '', b])[::2])) == [flow]
assert list(phases(capture([a,b,b]))) == [flow,load]
assert not list(phases(capture([b])))
for hz in (60,90,120,165,185,240):
    tokens=a.split()
    tokens[6]=f'{hz:x}'
    assert f'target_Hz={hz}' in next(phases(capture([' '.join(tokens),b])))
for i,value in enumerate(('0','1387','7','5b','1','2','3','4','65','65','1','65','65')):
    tokens = a.split()
    tokens[3+i] = value
    assert not list(phases(capture([' '.join(tokens),b]))), (i,value)
for i,value in enumerate(('0','1387','7','1000','fffffffff','4')):
    tokens = b.split()
    tokens[3+i] = value
    assert list(phases(capture([a,' '.join(tokens)]))) == [flow]
print('HES consecutive frame timings, queue overlap, global counters, resets and USB bounds OK')
