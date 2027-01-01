"""Test fallback ownership and the actual worker with simulated sleep and reset."""
from pathlib import Path
import subprocess,tempfile
s=Path('hes/display/reason243.inc').read_text()
worker=s[s.index('static Return243 return243;'):s.index('#endif',s.index('static Return243 return243;'))]
worker=worker.replace('__asm__ volatile("dsb sy" ::: "memory");','')
assert s.index('kernel_thread_start(hesFallback243')<s.index('nubStage243=hes_publish_dwc3')<s.index('return243.claim(Return243::normal)')<s.index('unsigned err=r.run')
src=r'''
#include "return243.h"
#include "liveqr243.h"
#include <cassert>
#include <thread>
#include <vector>
#include <cstdlib>
using wait_result_t=int;
unsigned calls,ends,mode;
std::vector<unsigned> marks;
Checkpoint243 title243;
extern "C" unsigned hes_poll243(){return 0;}
void hes_checkpoint243(unsigned v){marks.push_back(v);}
unsigned elapsed=0,progress=0;
void IOSleep(unsigned ms){elapsed+=ms;}
void hes_live243(unsigned field,unsigned value){
    unsigned times[]={0,100,1000,5000,5000};
    assert(progress<5 && field==15+progress && value==1 && elapsed==times[progress]);
    ++progress;
}
int current_thread(){return 0;}
void thread_terminate(int){ends++;}
int hesPsci243(unsigned,unsigned){abort();}
uintptr_t ml_io_map(unsigned,unsigned){abort();}
struct Reason146{
 unsigned remaining=15;
 template<class M,class S,class T,class P,class F>
 unsigned run(M,S,T,P,F show){
    ++calls;
    assert(calls==1);
    show(0);
    if(mode==2)return 10;
    remaining=1; show(0); remaining=0; show(16);return 17;
 }
};
''' + worker + r'''
int main(int argc,char**argv){
 assert(argc==2);
 mode=atoi(argv[1]);
 std::vector<uint32_t> screen(panelW*panelH);
 title243.screen=screen.data();
 if(!mode)assert(return243.claim(Return243::normal));
 hesFallback243(nullptr,0);
 assert(screen[1310*panelW+750]==0xffffffffu);
 assert(ends==1 && progress==(mode?5u:4u));
 if(!mode)assert(!calls && marks.empty());
 else {
    assert(calls==1 && return243.done() && !return243.claim(Return243::normal));
    assert(marks==(mode==2?std::vector<unsigned>{17,20}:std::vector<unsigned>{17,18,19,20}));
    for(unsigned i=0;i<screen.size();i++)if(screen[i] && i%panelW>=1200)
        assert(i%panelW>=1200 && i%panelW<1344 && i/panelW>=1450 && i/panelW<1510);
 }
 for(unsigned n=0;n<128;n++){
    Return243 r;
    bool a=false,b=false;
    std::thread t([&](){a=r.claim(Return243::normal);});
    b=r.claim(Return243::fallback);
    t.join();assert(a!=b);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'test'
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-Ihes/display','-x','c++','-','-o',exe],input=src,text=True,check=True)
    for mode in range(3):
        subprocess.run([exe,str(mode)],check=True)
print('D1 normal, fallback, cancellation and 384 ownership races passed')
