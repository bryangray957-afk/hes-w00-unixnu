from pathlib import Path
from timing243 import classify,gap,target_fastboot,differential,hs3_absolute
for offset,name in zip((17,28,45,56,67,72,83),('preflight_denied','transition_failed','utmi_ready_other_trace',
        'utmi_reset_timeout','utmi_reset_success','event_cleanup_failed','other_preflight_flags')):
    assert hs3_absolute(65+offset,65)==name
    assert hs3_absolute(66.5+offset,65)=='inconclusive' 
for delta,label in [(0,'no_marker'),(6,'before_handoff_only'),(12,'preflight_denied_or_publication_interrupted'),
                    (18,'transition_failed'),(30,'utmi_ready_other_trace'),(36,'utmi_reset_timeout'),
                    (42,'reset_success_or_cleanup_failed'),(48,'other_preflight_flags')]:
    assert differential(64+delta,64)==label
    assert differential(65.5+delta,64)=='inconclusive'
assert differential(88,64)=='inconclusive' 
target=[{'USB Serial Number':'test','locationID':1}]
fb=[[6353,53261,3]]
assert target_fastboot(target,1,'test',fb)
assert not target_fastboot(target,2,'test',fb)
assert not target_fastboot(target,1,'other',fb)
assert not target_fastboot(target,1,'test',[[6353,1234,3]])
assert not target_fastboot(target*2,1,'test',fb)
assert not target_fastboot(target,1,'test',[])
import subprocess,tempfile
for i,name in enumerate(('all_ones','cleared_after_timeout','still_set'),1):
    assert classify(65+i*5,65,'dctl')==name
    assert classify(65+i*5+1.2,65,'dctl')=='inconclusive'
assert classify(65,65,'dctl')=='inconclusive'
for i,name in enumerate(('only_pipe_stopped','all_running','changed_or_other_clocks_stopped'),1):
    assert classify(65+i*5,65,'pipe')==name
    assert classify(65+i*5-1.2,65,'pipe')=='inconclusive'
for i,name in enumerate(('pipe_selected_phys_awake_bits','pipe_selected_suspend_or_reset','mux_bits_set_or_changed'),1):
    assert classify(65+i*5,65,'mux')==name
    assert classify(65+i*5+1.2,65,'mux')=='inconclusive'
rows=[dict(devices=d,location=1,seconds=s) for d,s in [([[6353,53261,1]],0),([],1),([[6353,53261,2]],76)]]
assert gap(rows)==75
for bad in (rows[:2],rows+[rows[0]],[rows[0],rows[1],rows[0]]):
    try:gap(bad)
    except ValueError:continue
    raise AssertionError('accepted invalid transitions')
s=Path('hes/display/reason243.inc').read_text()
for i,name in enumerate(('preflight_denied','transition_failed','utmi_ready_other_trace','utmi_reset_timeout','utmi_reset_success','event_cleanup_failed','other_preflight_flags'),1):
    assert classify(65+i*5,65,'hs')==name
    assert classify(65+i*5+1.2,65,'hs')=='inconclusive'
body=s[s.index('            words[1]=0xa5000000u'):s.index('        }',s.index('            words[1]=0xa5000000u'))]
assert 'IOSleep(6000)' not in s and 'timing243' not in s
cpp='''
#include <cassert>
#include <cstdint>
unsigned wrapper[1024],clockPageData[32],regs[450];
uintptr_t ml_io_map(unsigned pa,unsigned size){
    assert(pa==0xa6f8000 && size==4096);
    return reinterpret_cast<uintptr_t>(wrapper);
}
unsigned sample(){
    auto sync=[](){};
    auto clockPage=clockPageData;
    auto dwc=regs;
'''+s[s.index('    volatile uint32_t *mux243='):s.index('    const unsigned beforePipe243=')]+'''
    return pipeSample243();
}
unsigned traceValue;
unsigned hes_reset_trace243(){return traceValue;}
unsigned hes_config_sample243(){return 0x5c2;}
unsigned test(unsigned stageHs243,unsigned trace,bool preview243=false,unsigned nubStage243=15,
              unsigned native=7,unsigned photo=0xbfbff000){
    struct {struct {unsigned stage;} bank;struct {unsigned step;} event;} u{{8},{7}};
    unsigned words[10]={};
    words[2]=native;
    words[8]=photo;
    traceValue=trace;
'''+body+'''
    bool record=stageHs243==3 && !trace && !preview243 && nubStage243==15 &&
                (native&7)==7 && (photo==0xbfbff000 || photo==0xbffff000);
    assert(words[8]==(record?(photo|0x5c2):photo));
    return words[1];
}
int main(){
    regs[72]=0x33313130u;
    for(auto &v:clockPageData)v=1;
    // Running PIPE is a candidate for warm SS. It still needs laneReady().
    assert(sample()==51);
    for(unsigned i=0;i<4;++i){
        const unsigned clocks[]={10,11,26,27};
        clockPageData[clocks[i]]|=1u<<31;
        assert(!sample());
        clockPageData[clocks[i]]=1;
    }
    clockPageData[28]|=1u<<31;
    assert(sample()==48);
    for(unsigned i=0;i<32;i++){
        unsigned bit=1u<<i;
        wrapper[0x808/4]=bit;
        assert(sample()==((bit&0x109)?50:48));
        wrapper[0x808/4]=0;
        regs[176]=bit;
        assert(sample()==((i==31 || i==17)?49:48));
        regs[176]=0;
        regs[128]=bit;
        assert(sample()==((i==31 || i==6)?49:48));
        regs[128]=0;
    }
    wrapper[0x808/4]=~0u;
    assert(!sample());
    for(unsigned stage=1;stage<=7;stage++)for(unsigned trace=0;trace<256;trace++)
        assert(test(stage,trace)==(0xa5000087u|(stage<<16)|(trace<<8)));
    unsigned photos[]={0xbfbff000,0xbffff000,0xbfbff00a,0xbfbffbff,0xbfbff009,0xc1202000};
    for(auto photo:photos)for(unsigned n=0;n<16;n++)for(unsigned native=0;native<8;native++){
        test(3,0,false,n,native,photo);
        test(3,0,true,n,native,photo);
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=tmp+'/test'
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True)
print('D243 timing and DCTL/PIPE classification passed')
